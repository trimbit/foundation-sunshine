/**
 * High-clarity WebGL2 video presenter for Mizar (/play).
 *
 * Bypasses Windows DWM DirectComposition / VideoProcessorBlt soft video overlays
 * by rendering hardware-decoded <video> frames into an exact physical-pixel
 * (devicePixelRatio-matched) WebGL2 canvas using Catmull-Rom bicubic resampling
 * and optional AMD FidelityFX Contrast Adaptive Sharpening (CAS).
 */

const VERT_SRC = `#version 300 es
precision highp float;
out vec2 vUv;
void main() {
  // Fullscreen triangle covering clip space [-1, 1] without vertex buffers
  vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
  gl_Position = vec4(pos, 0.0, 1.0);
  // Flip Y because video frames upload top-to-bottom into OpenGL texture coordinates
  vUv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);
}
`;

const FRAG_SRC = `#version 300 es
precision highp float;

uniform sampler2D uTex;
uniform vec2 uTexSize;
uniform vec2 uOutSize;
uniform float uSharpness;

in vec2 vUv;
out vec4 outColor;

vec3 sampleCatmullRom(sampler2D tex, vec2 uv, vec2 texSize) {
  vec2 samplePos = uv * texSize;
  vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
  vec2 f = samplePos - texPos1;

  vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
  vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
  vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
  vec2 w3 = f * f * (-0.5 + 0.5 * f);

  vec2 w12 = w1 + w2;
  vec2 offset12 = w2 / max(w12, vec2(1e-5));

  vec2 texPos0 = (texPos1 - 1.0) / texSize;
  vec2 texPos3 = (texPos1 + 2.0) / texSize;
  vec2 texPos12 = (texPos1 + offset12) / texSize;

  vec3 result = vec3(0.0);
  result += texture(tex, vec2(texPos12.x, texPos0.y)).rgb * (w12.x * w0.y);
  result += texture(tex, vec2(texPos0.x, texPos12.y)).rgb * (w0.x * w12.y);
  result += texture(tex, vec2(texPos12.x, texPos12.y)).rgb * (w12.x * w12.y);
  result += texture(tex, vec2(texPos3.x, texPos12.y)).rgb * (w3.x * w12.y);
  result += texture(tex, vec2(texPos12.x, texPos3.y)).rgb * (w12.x * w3.y);

  float weightSum =
    (w12.x * w0.y) +
    (w0.x * w12.y) +
    (w12.x * w12.y) +
    (w3.x * w12.y) +
    (w12.x * w3.y);
  return clamp(result / max(weightSum, 1e-5), 0.0, 1.0);
}

void main() {
  vec2 diff = abs(uOutSize - uTexSize);
  if (diff.x < 0.5 && diff.y < 0.5) {
    // Bit-exact 1:1 physical pixel match: bypass GL_LINEAR and CAS completely
    ivec2 maxCoord = max(ivec2(uTexSize) - ivec2(1), ivec2(0));
    ivec2 texCoord = clamp(
      ivec2(int(gl_FragCoord.x), int(uTexSize.y) - 1 - int(gl_FragCoord.y)),
      ivec2(0),
      maxCoord
    );
    outColor = vec4(texelFetch(uTex, texCoord, 0).rgb, 1.0);
    return;
  }
  if (diff.x <= 1.0 && diff.y <= 1.0) {
    // Near-1:1 physical pixel match: bypass resampling and CAS to keep 1px text untouched
    outColor = vec4(texture(uTex, vUv).rgb, 1.0);
    return;
  }

  vec3 e;
  if (uSharpness > 0.001) {
    // Use bilinear base + CAS (never stack Catmull-Rom negative lobes with CAS)
    e = texture(uTex, vUv).rgb;
    vec2 stepUv = 1.0 / max(uTexSize, vec2(1.0));
    vec3 b = texture(uTex, vUv + vec2(0.0, -stepUv.y)).rgb;
    vec3 d = texture(uTex, vUv + vec2(-stepUv.x, 0.0)).rgb;
    vec3 f = texture(uTex, vUv + vec2(stepUv.x, 0.0)).rgb;
    vec3 h = texture(uTex, vUv + vec2(0.0, stepUv.y)).rgb;

    vec3 mn = min(min(min(b, d), min(f, h)), e);
    vec3 mx = max(max(max(b, d), max(f, h)), e);

    vec3 amp = clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-5)), 0.0, 1.0);
    amp = sqrt(amp);

    float peak = -1.0 / mix(8.0, 5.0, clamp(uSharpness, 0.0, 1.0));
    vec3 w = amp * peak;
    e = clamp((e + (b + d + f + h) * w) / (1.0 + 4.0 * w), 0.0, 1.0);
  } else {
    e = sampleCatmullRom(uTex, vUv, uTexSize);
  }

  outColor = vec4(e, 1.0);
}
`;

function compileShader(gl, type, source) {
  const shader = gl.createShader(type);
  if (!shader) return null;
  gl.shaderSource(shader, source);
  gl.compileShader(shader);
  if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
    console.warn('[play] WebGL shader compile failed:', gl.getShaderInfoLog(shader));
    gl.deleteShader(shader);
    return null;
  }
  return shader;
}

/**
 * Compute the rendered video content rectangle inside an element box for a given object-fit mode.
 * Single source of truth shared by WebGlVideoRenderer, StreamInputHandler, and WebRtcStreamSession.
 */
export function computeVideoContentRect(elementWidth, elementHeight, videoWidth, videoHeight, fitMode = 'contain') {
  const ew = Number(elementWidth) || 0;
  const eh = Number(elementHeight) || 0;
  const vw = Number(videoWidth) || 0;
  const vh = Number(videoHeight) || 0;
  if (ew <= 0 || eh <= 0) {
    return { offsetX: 0, offsetY: 0, width: ew, height: eh };
  }
  const normalizedFit = fitMode === 'cover' || fitMode === 'fill' ? fitMode : 'contain';
  if (vw <= 0 || vh <= 0 || normalizedFit === 'fill') {
    return { offsetX: 0, offsetY: 0, width: ew, height: eh };
  }

  const videoAspect = vw / vh;
  const elemAspect = ew / eh;
  let contentW = ew;
  let contentH = eh;
  let offsetX = 0;
  let offsetY = 0;

  if (normalizedFit === 'cover') {
    if (elemAspect > videoAspect) {
      contentH = ew / videoAspect;
      offsetY = (eh - contentH) / 2;
    } else if (elemAspect < videoAspect) {
      contentW = eh * videoAspect;
      offsetX = (ew - contentW) / 2;
    }
  } else if (elemAspect > videoAspect) {
    contentW = eh * videoAspect;
    offsetX = (ew - contentW) / 2;
  } else if (elemAspect < videoAspect) {
    contentH = ew / videoAspect;
    offsetY = (eh - contentH) / 2;
  }

  return { offsetX, offsetY, width: contentW, height: contentH };
}

/**
 * Returns true when the negotiated video profile requires native <video> presentation
 * because WebGL2's 8-bit RGBA/UNSIGNED_BYTE SDR pipeline would truncate 10-bit depth,
 * BT.2020 gamut, or HDR (PQ/HLG) transfer curves.
 */
export function shouldBypassWebGlForVideoProfile(profile) {
  if (!profile || typeof profile !== 'object') return false;
  const bitDepth = Number(profile.bitDepth);
  const colorSpace = typeof profile.colorSpace === 'string' ? profile.colorSpace.toLowerCase() : '';
  const hdrMode = typeof profile.hdrMode === 'string' ? profile.hdrMode.toLowerCase() : '';
  return (
    (hdrMode !== '' && hdrMode !== 'sdr') ||
    bitDepth >= 10 ||
    colorSpace === 'bt2020' ||
    colorSpace === 'rec2020'
  );
}

export class WebGlVideoRenderer {
  constructor({ videoEl, canvasEl, sharpness = 0.35, fitMode = 'contain', colorSpace = 'bt709', onFallback }) {
    this.videoEl = videoEl;
    this.canvasEl = canvasEl;
    this.sharpness = Number(sharpness) || 0;
    this.fitMode = fitMode === 'cover' || fitMode === 'fill' ? fitMode : 'contain';
    this.colorSpace = colorSpace === 'p3' ? 'p3' : 'bt709';
    this.onFallback = onFallback || (() => {});

    this.gl = null;
    this.program = null;
    this.texture = null;
    this.uniforms = {};
    this.running = false;
    this.contextLost = false;
    this.contextLostTimer = null;
    this.consecutiveRenderErrors = 0;
    this.vfcHandle = null;
    this.rafHandle = null;
    this.resizeObserver = null;
    this.contextLostHandler = null;
    this.contextRestoredHandler = null;
    this.windowResizeHandler = null;
    this.videoResizeHandler = null;
    this.layoutDirty = true;
    this.lastVideoWidth = 0;
    this.lastVideoHeight = 0;
    this.lastDpr = 0;
    this.lastStyle = { left: '', top: '', width: '', height: '' };
    this.lastRenderWidth = 0;
    this.lastRenderHeight = 0;
  }

  _initGlResources(gl) {
    const vs = compileShader(gl, gl.VERTEX_SHADER, VERT_SRC);
    const fs = compileShader(gl, gl.FRAGMENT_SHADER, FRAG_SRC);
    if (!vs || !fs) {
      if (vs) gl.deleteShader(vs);
      if (fs) gl.deleteShader(fs);
      return { ok: false, reason: 'WebGL2 shader error' };
    }

    const program = gl.createProgram();
    if (!program) {
      gl.deleteShader(vs);
      gl.deleteShader(fs);
      return { ok: false, reason: 'WebGL2 program error' };
    }
    gl.attachShader(program, vs);
    gl.attachShader(program, fs);
    gl.linkProgram(program);
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
      console.warn('[play] WebGL program link failed:', gl.getProgramInfoLog(program));
      gl.deleteProgram(program);
      return { ok: false, reason: 'WebGL2 link error' };
    }

    const tex = gl.createTexture();
    if (!tex) {
      gl.deleteProgram(program);
      return { ok: false, reason: 'WebGL2 texture error' };
    }
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);

    this.program = program;
    this.texture = tex;
    this.uniforms = {
      uTex: gl.getUniformLocation(program, 'uTex'),
      uTexSize: gl.getUniformLocation(program, 'uTexSize'),
      uOutSize: gl.getUniformLocation(program, 'uOutSize'),
      uSharpness: gl.getUniformLocation(program, 'uSharpness'),
    };
    return { ok: true };
  }

  _cancelPendingFrame() {
    if (this.vfcHandle !== null) {
      if (this.videoEl && typeof this.videoEl.cancelVideoFrameCallback === 'function') {
        try {
          this.videoEl.cancelVideoFrameCallback(this.vfcHandle);
        } catch (_) {}
      }
      this.vfcHandle = null;
    }
    if (this.rafHandle !== null) {
      cancelAnimationFrame(this.rafHandle);
      this.rafHandle = null;
    }
  }

  _clearContextLostTimer() {
    if (this.contextLostTimer !== null) {
      clearTimeout(this.contextLostTimer);
      this.contextLostTimer = null;
    }
  }

  start() {
    if (this.running || !this.videoEl || !this.canvasEl) return false;

    const gl = this.canvasEl.getContext('webgl2', {
      alpha: false,
      antialias: false,
      depth: false,
      stencil: false,
      desynchronized: true,
      powerPreference: 'high-performance',
      preserveDrawingBuffer: false,
    });
    if (!gl) {
      console.warn('[play] WebGL2 unavailable, falling back to native <video>');
      this.onFallback('WebGL2 unavailable');
      return false;
    }

    const init = this._initGlResources(gl);
    if (!init.ok) {
      this.onFallback(init.reason);
      return false;
    }

    this.gl = gl;
    this._applyColorSpace(gl);
    this.contextLost = false;
    this.consecutiveRenderErrors = 0;
    this.layoutDirty = true;
    this.lastVideoWidth = 0;
    this.lastVideoHeight = 0;
    this.lastDpr = 0;
    this.lastStyle = { left: '', top: '', width: '', height: '' };

    this.contextLostHandler = (e) => {
      e.preventDefault();
      this.contextLost = true;
      this._cancelPendingFrame();
      this.program = null;
      this.texture = null;
      this.uniforms = {};
      this._clearContextLostTimer();
      this.contextLostTimer = setTimeout(() => {
        this.contextLostTimer = null;
        if (this.running && this.contextLost) {
          this.stop();
          this.onFallback('WebGL2 context lost');
        }
      }, 3000);
    };
    this.contextRestoredHandler = () => {
      this._clearContextLostTimer();
      if (!this.running || !this.gl) return;
      const restored = this._initGlResources(this.gl);
      if (!restored.ok) {
        this.stop();
        this.onFallback('WebGL2 context restore failed');
        return;
      }
      this._applyColorSpace(this.gl);
      this.contextLost = false;
      this.consecutiveRenderErrors = 0;
      this.layoutDirty = true;
      this.syncSize(true);
      this.renderOnce();
      this._scheduleNextFrame();
    };
    this.canvasEl.addEventListener('webglcontextlost', this.contextLostHandler);
    this.canvasEl.addEventListener('webglcontextrestored', this.contextRestoredHandler);

    this.videoResizeHandler = () => {
      this.layoutDirty = true;
      this.syncSize(true);
      this.renderOnce();
    };
    this.videoEl.addEventListener('resize', this.videoResizeHandler);

    if (typeof ResizeObserver !== 'undefined') {
      this.resizeObserver = new ResizeObserver(() => {
        this.layoutDirty = true;
        this.syncSize(true);
        this.renderOnce();
      });
      this.resizeObserver.observe(this.videoEl);
    } else if (typeof window !== 'undefined') {
      this.windowResizeHandler = () => {
        this.layoutDirty = true;
        this.syncSize(true);
        this.renderOnce();
      };
      window.addEventListener('resize', this.windowResizeHandler);
    }

    this.running = true;
    this.syncSize(true);
    this._scheduleNextFrame();
    return true;
  }

  _applyColorSpace(gl) {
    if (!gl) return;
    const glCs = this.colorSpace === 'p3' ? 'display-p3' : 'srgb';
    try {
      if ('drawingBufferColorSpace' in gl) {
        gl.drawingBufferColorSpace = glCs;
      }
      if ('unpackColorSpace' in gl) {
        gl.unpackColorSpace = glCs;
      }
    } catch {
      // Browser does not support requested WebGL2 color space; keep default sRGB.
    }
  }

  setColorSpace(colorSpace) {
    const next = colorSpace === 'p3' ? 'p3' : 'bt709';
    if (this.colorSpace === next) return;
    this.colorSpace = next;
    this._applyColorSpace(this.gl);
    this.renderOnce();
  }

  setSharpness(sharpness) {
    this.sharpness = Math.max(0, Math.min(1, Number(sharpness) || 0));
    this.renderOnce();
  }

  setFitMode(fitMode) {
    const next = fitMode === 'cover' || fitMode === 'fill' ? fitMode : 'contain';
    if (this.fitMode === next) return;
    this.fitMode = next;
    this.layoutDirty = true;
    this.syncSize(true);
    this.renderOnce();
  }

  syncSize(force = false) {
    if (!this.canvasEl || !this.videoEl) return;
    const vw = this.videoEl.videoWidth || 0;
    const vh = this.videoEl.videoHeight || 0;
    const dpr = typeof window !== 'undefined' ? (window.devicePixelRatio || 1) : 1;

    if (
      !force &&
      !this.layoutDirty &&
      vw === this.lastVideoWidth &&
      vh === this.lastVideoHeight &&
      dpr === this.lastDpr
    ) {
      return;
    }

    const rect = this.videoEl.getBoundingClientRect();
    if (!rect.width || !rect.height) return;

    const { offsetX, offsetY, width: contentW, height: contentH } = computeVideoContentRect(
      rect.width,
      rect.height,
      vw,
      vh,
      this.fitMode
    );

    const parentRect = this.canvasEl.offsetParent?.getBoundingClientRect() || { left: 0, top: 0 };
    let physW = Math.max(1, Math.round(contentW * dpr));
    let physH = Math.max(1, Math.round(contentH * dpr));
    let snappedW = contentW;
    let snappedH = contentH;
    if (vw > 0 && vh > 0 && Math.abs(physW - vw) <= 1 && Math.abs(physH - vh) <= 1) {
      physW = vw;
      physH = vh;
      snappedW = vw / dpr;
      snappedH = vh / dpr;
    }
    const leftPhys = Math.round((rect.left - parentRect.left + offsetX) * dpr);
    const topPhys = Math.round((rect.top - parentRect.top + offsetY) * dpr);
    const cssLeft = `${leftPhys / dpr}px`;
    const cssTop = `${topPhys / dpr}px`;
    const cssW = `${snappedW}px`;
    const cssH = `${snappedH}px`;

    if (this.lastStyle.left !== cssLeft) {
      this.canvasEl.style.left = cssLeft;
      this.lastStyle.left = cssLeft;
    }
    if (this.lastStyle.top !== cssTop) {
      this.canvasEl.style.top = cssTop;
      this.lastStyle.top = cssTop;
    }
    if (this.lastStyle.width !== cssW) {
      this.canvasEl.style.width = cssW;
      this.lastStyle.width = cssW;
    }
    if (this.lastStyle.height !== cssH) {
      this.canvasEl.style.height = cssH;
      this.lastStyle.height = cssH;
    }

    if (this.canvasEl.width !== physW || this.canvasEl.height !== physH) {
      this.canvasEl.width = physW;
      this.canvasEl.height = physH;
    }
    this.lastRenderWidth = physW;
    this.lastRenderHeight = physH;
    this.lastVideoWidth = vw;
    this.lastVideoHeight = vh;
    this.lastDpr = dpr;
    this.layoutDirty = false;
  }

  getRenderDimensions() {
    return {
      width: this.lastRenderWidth,
      height: this.lastRenderHeight,
    };
  }

  renderOnce() {
    if (!this.running || this.contextLost || !this.gl || !this.program || !this.texture || !this.videoEl || !this.canvasEl) {
      return;
    }
    const vw = this.videoEl.videoWidth;
    const vh = this.videoEl.videoHeight;
    if (!vw || !vh || this.videoEl.readyState < 2) return;

    const dpr = typeof window !== 'undefined' ? (window.devicePixelRatio || 1) : 1;
    if (
      this.layoutDirty ||
      vw !== this.lastVideoWidth ||
      vh !== this.lastVideoHeight ||
      dpr !== this.lastDpr
    ) {
      this.syncSize(false);
    }

    const gl = this.gl;
    const outW = this.canvasEl.width;
    const outH = this.canvasEl.height;
    if (!outW || !outH) return;

    try {
      gl.viewport(0, 0, outW, outH);
      gl.useProgram(this.program);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, this.texture);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, this.videoEl);

      gl.uniform1i(this.uniforms.uTex, 0);
      gl.uniform2f(this.uniforms.uTexSize, vw, vh);
      gl.uniform2f(this.uniforms.uOutSize, outW, outH);
      gl.uniform1f(this.uniforms.uSharpness, this.sharpness);

      gl.drawArrays(gl.TRIANGLES, 0, 3);
      this.consecutiveRenderErrors = 0;
    } catch (err) {
      this.consecutiveRenderErrors += 1;
      console.warn('[play] WebGL2 frame render failed:', err);
      if (this.consecutiveRenderErrors >= 3) {
        this.stop();
        this.onFallback('WebGL2 render error');
      }
    }
  }

  _scheduleNextFrame() {
    if (!this.running || this.contextLost || !this.videoEl) return;
    if (typeof this.videoEl.requestVideoFrameCallback === 'function') {
      this.vfcHandle = this.videoEl.requestVideoFrameCallback(() => {
        this.vfcHandle = null;
        this.renderOnce();
        this._scheduleNextFrame();
      });
    } else {
      this.rafHandle = requestAnimationFrame(() => {
        this.rafHandle = null;
        this.renderOnce();
        this._scheduleNextFrame();
      });
    }
  }

  stop() {
    this.running = false;
    this.contextLost = false;
    this._clearContextLostTimer();
    this._cancelPendingFrame();
    if (this.resizeObserver) {
      this.resizeObserver.disconnect();
      this.resizeObserver = null;
    }
    if (this.windowResizeHandler && typeof window !== 'undefined') {
      window.removeEventListener('resize', this.windowResizeHandler);
      this.windowResizeHandler = null;
    }
    if (this.videoEl && this.videoResizeHandler) {
      this.videoEl.removeEventListener('resize', this.videoResizeHandler);
      this.videoResizeHandler = null;
    }
    if (this.canvasEl && this.contextLostHandler) {
      this.canvasEl.removeEventListener('webglcontextlost', this.contextLostHandler);
      this.contextLostHandler = null;
    }
    if (this.canvasEl && this.contextRestoredHandler) {
      this.canvasEl.removeEventListener('webglcontextrestored', this.contextRestoredHandler);
      this.contextRestoredHandler = null;
    }
    if (this.gl) {
      if (this.texture) {
        this.gl.deleteTexture(this.texture);
        this.texture = null;
      }
      if (this.program) {
        this.gl.deleteProgram(this.program);
        this.program = null;
      }
      this.gl = null;
    }
    this.uniforms = {};
    this.layoutDirty = true;
    this.lastVideoWidth = 0;
    this.lastVideoHeight = 0;
    this.lastDpr = 0;
    this.lastStyle = { left: '', top: '', width: '', height: '' };
    this.lastRenderWidth = 0;
    this.lastRenderHeight = 0;
  }
}
