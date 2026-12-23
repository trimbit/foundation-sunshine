import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { effectScope, ref } from '../../src_assets/common/play/node_modules/vue/index.mjs';
import {
  buildConnectOptions,
  clampFormToHostLimits,
  createDefaultPlayForm,
  resolveHostStreamLimits,
} from '../../src_assets/common/play/src/play_settings.js';
import { createStreamState, useStreamSession } from '../../src_assets/common/play/src/use_stream_session.js';
import { fileURLToPath } from 'node:url';
import {
  CLIENT_ID_STORAGE_KEY,
  WebRtcStreamSession,
  buildOfferPayload,
  classifyFreezeDelta,
  getOrCreateClientId,
  jitterTargetForMode,
  normalizeHostDisplays,
  normalizeServerCapabilities,
  preferVideoCodec,
  resolveStatsPollingIntervalMs,
  setCsrfHeadersProvider,
  waitForIceGathering,
} from '../../src_assets/common/play/src/webrtc_session.js';
import {
  StreamInputHandler,
  createInitialTouchState,
} from '../../src_assets/common/play/src/input_handler.js';
import {
  WebGlVideoRenderer,
  computeVideoContentRect,
  shouldBypassWebGlForVideoProfile,
} from '../../src_assets/common/play/src/webgl_renderer.js';

test('resolveStatsPollingIntervalMs adapts between 1Hz active and 5s idle', () => {
  assert.equal(resolveStatsPollingIntervalMs({ uiVisible: true, abrActive: false }), 1000);
  assert.equal(resolveStatsPollingIntervalMs({ uiVisible: false, abrActive: true }), 1000);
  assert.equal(resolveStatsPollingIntervalMs({ uiVisible: false, abrActive: false }), 5000);
});

test('WebRtcStreamSession enforces SCTP maxMessageSize & bufferedAmount on control JSON', () => {
  const sent = [];
  const session = new WebRtcStreamSession();
  session.pc = { sctp: { maxMessageSize: 1024 } };
  session.controlChannel = {
    readyState: 'open',
    bufferedAmount: 0,
    send(data) {
      sent.push(data);
    },
  };

  assert.equal(session.sendClipboardText('hello'), true);
  assert.equal(sent.length, 1);

  assert.equal(session.sendClipboardPng('A'.repeat(2048)), false);
  assert.equal(sent.length, 1);

  session.controlChannel.bufferedAmount = 2 * 1024 * 1024;
  assert.equal(session.sendControlJson({ type: 'idr' }), false);
  assert.equal(sent.length, 1);
});

test('jitterTargetForMode maps 3-tier modes declaratively (ultra=0, balanced=20, smooth=auto)', () => {
  assert.equal(jitterTargetForMode('ultra'), 0);
  assert.equal(jitterTargetForMode('balanced'), 20);
  assert.equal(jitterTargetForMode('smooth'), 'auto');
  assert.equal(jitterTargetForMode('unknown'), 0);
});

test('WebRtcStreamSession disconnect({ beacon: true }) uses keepalive fetch with CSRF header', async () => {
  const fetchCalls = [];
  const prevDoc = globalThis.document;
  const prevWin = globalThis.window;
  const prevFetch = globalThis.fetch;

  globalThis.document = { cookie: '__Host-sunshine_csrf=csrf-secret-123' };
  globalThis.window = { location: { port: '47990' } };
  globalThis.fetch = async (url, init) => {
    fetchCalls.push({ url, init });
    return { ok: true };
  };

  try {
    const session = new WebRtcStreamSession();
    session.sessionId = 'sess-beacon-1';
    await session.disconnect({ beacon: true, notifyServer: true });
    assert.equal(fetchCalls.length, 1);
    assert.equal(fetchCalls[0].url, '/api/webrtc/stop');
    assert.equal(fetchCalls[0].init.method, 'POST');
    assert.equal(fetchCalls[0].init.keepalive, true);
    assert.equal(fetchCalls[0].init.headers['X-CSRF-Token'], 'csrf-secret-123');
    assert.equal(JSON.parse(fetchCalls[0].init.body).sessionId, 'sess-beacon-1');

    // Custom CSRF provider overrides cookie extraction (used by Win shell).
    setCsrfHeadersProvider(() => ({ 'X-CSRF-Token': 'provider-token-456' }));
    const session2 = new WebRtcStreamSession();
    session2.sessionId = 'sess-beacon-2';
    await session2.disconnect({ beacon: true, notifyServer: true });
    assert.equal(fetchCalls.length, 2);
    assert.equal(fetchCalls[1].init.headers['X-CSRF-Token'], 'provider-token-456');

    // Without CSRF cookie or provider (e.g. Mac), no X-CSRF-Token header is injected.
    setCsrfHeadersProvider(null);
    globalThis.document = { cookie: '' };
    const session3 = new WebRtcStreamSession();
    session3.sessionId = 'sess-beacon-3';
    await session3.disconnect({ beacon: true, notifyServer: true });
    assert.equal(fetchCalls.length, 3);
    assert.equal(fetchCalls[2].init.headers['X-CSRF-Token'], undefined);
  } finally {
    setCsrfHeadersProvider(null);
    if (prevDoc === undefined) delete globalThis.document;
    else globalThis.document = prevDoc;
    if (prevWin === undefined) delete globalThis.window;
    else globalThis.window = prevWin;
    globalThis.fetch = prevFetch;
  }
});

test('StreamInputHandler iOS mode allows pinching back down when already zoomed', () => {
  const gestures = [];
  const sent = [];
  const handler = new StreamInputHandler({
    targetEl: {},
    videoEl: {
      videoWidth: 1920,
      videoHeight: 1080,
      getBoundingClientRect: () => ({ left: 0, top: 0, width: 1000, height: 500 }),
    },
    session: { sendControlBinary: (b) => sent.push(b), sendMotionBinary: () => {} },
    onViewportGesture: (g) => gestures.push(g),
    getViewportScale: () => 2.0,
    options: { touchMode: 'ios' },
  });

  const makeTouchEvent = (type, pts) => ({
    type,
    target: {},
    preventDefault() {},
    touches: pts,
    changedTouches: pts,
  });

  handler._handleTouchStart(
    makeTouchEvent('touchstart', [
      { identifier: 1, clientX: 200, clientY: 200, target: {} },
      { identifier: 2, clientX: 400, clientY: 200, target: {} },
    ])
  );
  handler._handleTouchMove(
    makeTouchEvent('touchmove', [
      { identifier: 1, clientX: 240, clientY: 200, target: {} },
      { identifier: 2, clientX: 360, clientY: 200, target: {} },
    ])
  );

  assert.equal(gestures.length, 1);
  assert.ok(gestures[0].scaleFactor < 1, `expected scaleFactor < 1 when pinching in, got ${gestures[0].scaleFactor}`);
});

test('StreamInputHandler handles touchcancel without synthetic clicks and preserves mouseup after touch', () => {
  const sent = [];
  const shortcuts = [];
  const handler = new StreamInputHandler({
    targetEl: {},
    videoEl: {
      videoWidth: 1920,
      videoHeight: 1080,
      getBoundingClientRect: () => ({ left: 0, top: 0, width: 1000, height: 500 }),
    },
    session: { sendControlBinary: (b) => sent.push(b), sendMotionBinary: () => {} },
    onShortcut: (a) => shortcuts.push(a),
    options: { touchMode: 'trackpad' },
  });

  // Two-finger touchcancel must NOT emit right click
  handler._handleTouchStart({
    type: 'touchstart',
    target: {},
    preventDefault() {},
    touches: [
      { identifier: 1, clientX: 100, clientY: 100, target: {} },
      { identifier: 2, clientX: 150, clientY: 100, target: {} },
    ],
    changedTouches: [],
  });
  handler._handleTouchEnd({
    type: 'touchcancel',
    target: {},
    preventDefault() {},
    touches: [],
    changedTouches: [],
  });
  assert.equal(sent.length, 0);
  assert.equal(shortcuts.length, 0);

  // Touch state resets cleanly via single createInitialTouchState() helper
  assert.deepEqual(handler.touch, createInitialTouchState());

  // PointerEvent mouse input works immediately after touch/pen (0ms delay, no 500ms mouse-swallow hack)
  handler.pressedMouseButtons.add(1);
  handler._onPointerUp({ pointerType: 'mouse', button: 0, clientX: 500, clientY: 250, preventDefault() {} });
  assert.equal(handler.pressedMouseButtons.size, 0);
  assert.equal(sent.length, 1);

  // Real mouse pointerdown works immediately after touch while touch pointerdown & emulated touch mouse events are ignored
  sent.length = 0;
  const prevDoc = globalThis.document;
  globalThis.document = { activeElement: handler.targetEl };
  try {
    handler._onPointerDown({ pointerType: 'touch', button: 0, clientX: 500, clientY: 250, preventDefault() {} });
    handler._handleMouseDown({
      button: 0,
      clientX: 500,
      clientY: 250,
      sourceCapabilities: { firesTouchEvents: true },
      preventDefault() {},
    });
    assert.equal(sent.length, 0, 'emulated touch mouse events and touch pointerdowns must not fire mouse clicks');
    handler._onPointerDown({ pointerType: 'mouse', button: 0, clientX: 500, clientY: 250, preventDefault() {} });
    assert.equal(sent.length, 1, 'real mouse pointerdown must fire immediately without 500ms touch cooldown');
    handler._onPointerUp({ pointerType: 'mouse', button: 0, clientX: 500, clientY: 250, preventDefault() {} });
  } finally {
    if (prevDoc === undefined) delete globalThis.document;
    else globalThis.document = prevDoc;
  }

  // Unified trackpadSensitivity clamping matches play_settings [0.6, 3.0]
  handler.updateOptions({ trackpadSensitivity: 0.1 });
  assert.equal(handler.options.trackpadSensitivity, 0.6);
  handler.updateOptions({ trackpadSensitivity: 9.0 });
  assert.equal(handler.options.trackpadSensitivity, 3.0);

  // Pen pressure=0 maps to 0.01 (not 0.5) and rotation stays strictly in 0..359
  sent.length = 0;
  handler._sendPenFromPointerEvent(
    { clientX: 500, clientY: 250, buttons: 1, pressure: 0, tiltX: 45, tiltY: -0.01 },
    0x01
  );
  assert.equal(sent.length, 1);
  const view = new DataView(sent[0].buffer, sent[0].byteOffset, sent[0].byteLength);
  assert.ok(Math.abs(view.getFloat32(20, true) - 0.01) < 1e-6);
  const rot = view.getUint16(24, true);
  assert.ok(rot >= 0 && rot < 360, `rotation out of 0..359: ${rot}`);
});

test('WebGlVideoRenderer avoids per-frame layout reflow and falls back after repeated render errors', () => {
  let layoutReads = 0;
  const listeners = new Map();
  let texCalls = 0;
  let shouldThrow = false;
  const fallbacks = [];

  const mockGl = {
    VERTEX_SHADER: 1,
    FRAGMENT_SHADER: 2,
    COMPILE_STATUS: 3,
    LINK_STATUS: 4,
    TEXTURE_2D: 5,
    TEXTURE_WRAP_S: 6,
    TEXTURE_WRAP_T: 7,
    TEXTURE_MIN_FILTER: 8,
    TEXTURE_MAG_FILTER: 9,
    CLAMP_TO_EDGE: 10,
    LINEAR: 11,
    TEXTURE0: 12,
    RGBA: 13,
    UNSIGNED_BYTE: 14,
    TRIANGLES: 15,
    createShader: () => ({}),
    shaderSource() {},
    compileShader() {},
    getShaderParameter: () => true,
    deleteShader() {},
    createProgram: () => ({}),
    attachShader() {},
    linkProgram() {},
    getProgramParameter: () => true,
    deleteProgram() {},
    createTexture: () => ({}),
    bindTexture() {},
    texParameteri() {},
    deleteTexture() {},
    getUniformLocation: (_, name) => name,
    viewport() {},
    useProgram() {},
    activeTexture() {},
    texImage2D() {
      texCalls += 1;
      if (shouldThrow) throw new Error('tex failure');
    },
    uniform1i() {},
    uniform2f() {},
    uniform1f() {},
    drawArrays() {},
  };

  const videoEl = {
    videoWidth: 1920,
    videoHeight: 1080,
    readyState: 4,
    getBoundingClientRect() {
      layoutReads += 1;
      return { left: 0, top: 0, width: 960, height: 540 };
    },
    addEventListener(name, fn) {
      listeners.set(`v:${name}`, fn);
    },
    removeEventListener(name) {
      listeners.delete(`v:${name}`);
    },
    requestVideoFrameCallback() {
      return 1;
    },
    cancelVideoFrameCallback() {},
  };

  const canvasEl = {
    width: 0,
    height: 0,
    style: { left: '', top: '', width: '', height: '' },
    offsetParent: {
      getBoundingClientRect: () => ({ left: 0, top: 0 }),
    },
    getContext: () => mockGl,
    addEventListener(name, fn) {
      listeners.set(`c:${name}`, fn);
    },
    removeEventListener(name) {
      listeners.delete(`c:${name}`);
    },
  };

  const renderer = new WebGlVideoRenderer({
    videoEl,
    canvasEl,
    onFallback: (reason) => fallbacks.push(reason),
  });

  assert.equal(renderer.start(), true);
  const readsAfterStart = layoutReads;
  renderer.renderOnce();
  renderer.renderOnce();
  renderer.renderOnce();
  assert.equal(layoutReads, readsAfterStart, 'steady-state renderOnce must not trigger layout reflow');
  assert.equal(texCalls, 3);

  shouldThrow = true;
  renderer.renderOnce();
  renderer.renderOnce();
  assert.equal(fallbacks.length, 0);
  renderer.renderOnce();
  assert.equal(fallbacks.length, 1);
  assert.equal(renderer.running, false);
});

test('WebRtcStreamSession.ensureVideoPlayback falls back to muted play on autoplay NotAllowedError', async () => {
  let mutedCallbackCount = 0;
  let playAttempts = 0;
  const session = new WebRtcStreamSession({
    onAutoplayMuted: () => {
      mutedCallbackCount += 1;
    },
  });

  const videoEl = {
    srcObject: { id: 'stream-1' },
    muted: false,
    play() {
      playAttempts += 1;
      if (!this.muted) {
        const err = new Error('The request is not allowed by the user agent');
        err.name = 'NotAllowedError';
        return Promise.reject(err);
      }
      return Promise.resolve();
    },
  };

  session.videoEl = videoEl;
  const ok = await session.ensureVideoPlayback();
  assert.equal(ok, true);
  assert.equal(playAttempts, 2);
  assert.equal(videoEl.muted, true);
  assert.equal(mutedCallbackCount, 1);
});

test('WebRtcStreamSession.ensureVideoPlayback does not mute audio on AbortError or non-autoplay errors', async () => {
  for (const errName of ['AbortError', 'NotSupportedError', '']) {
    let mutedCallbackCount = 0;
    let playAttempts = 0;
    const session = new WebRtcStreamSession({
      onAutoplayMuted: () => {
        mutedCallbackCount += 1;
      },
    });
    const videoEl = {
      srcObject: { id: 'stream-abort' },
      muted: false,
      play() {
        playAttempts += 1;
        const err = new Error(`Simulated ${errName || 'unknown'} error`);
        err.name = errName;
        return Promise.reject(err);
      },
    };
    session.videoEl = videoEl;
    const ok = await session.ensureVideoPlayback();
    assert.equal(ok, false);
    assert.equal(playAttempts, 1, `should not retry muted play on ${errName || 'empty error name'}`);
    assert.equal(videoEl.muted, false, `must keep audio unmuted on ${errName || 'empty error name'}`);
    assert.equal(mutedCallbackCount, 0);
  }
});

test('shouldBypassWebGlForVideoProfile bypasses 8-bit WebGL2 for 10-bit, HDR, and BT.2020 profiles', () => {
  assert.equal(shouldBypassWebGlForVideoProfile(null), false);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 8, colorSpace: 'bt709', hdrMode: 'sdr' }), false);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 8, colorSpace: 'p3', hdrMode: 'sdr' }), false);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 10, colorSpace: 'bt709', hdrMode: 'sdr' }), true);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 8, colorSpace: 'bt2020', hdrMode: 'sdr' }), true);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 8, colorSpace: 'bt709', hdrMode: 'pq' }), true);
  assert.equal(shouldBypassWebGlForVideoProfile({ bitDepth: 10, colorSpace: 'bt2020', hdrMode: 'hlg' }), true);
});

function createTestStream(t, { hasTurnRelay = false, showHudToast, clearHudToast } = {}) {
  const scope = effectScope();
  const state = createStreamState();
  const noop = () => {};
  const form = { ...createDefaultPlayForm(), backgroundFpsMode: 'hidden', enableAbr: false };
  const previousDocument = globalThis.document;
  globalThis.document = { hasFocus: () => true };
  t.after(() => {
    scope.stop();
    if (previousDocument === undefined) delete globalThis.document;
    else globalThis.document = previousDocument;
  });
  const stream = scope.run(() => useStreamSession({
    streamState: state, form, serverConfig: { hasTurnRelay, capabilities: {} },
    showHudToast: showHudToast || noop, clearHudToast: clearHudToast || noop, closeActiveDrawer: noop, clampHudPosition: noop,
    stageRef: ref(null), hudState: ref('expanded'),
    isUnmounted: () => false, isStatsUiVisible: ref(false), videoRef: ref(null),
    errorMsg: ref(''), warningMsg: ref(''), activeDrawer: ref(null), customOverlayRef: ref(null),
    customButtonsEditing: ref(false), hudKeysOpen: ref(false), hudEdgeHidden: ref(false),
    viewportCtx: {
      effectiveVideoFitMode: ref('contain'), windowResolution: ref({ width: 1280, height: 720 }),
      viewport: {}, keyboardLiftY: ref(0), syncBaselineViewportHeight: noop,
      syncWindowMetrics: noop, resetViewportState: noop,
    },
    displaysCtx: { resetDisplayState: noop, refreshHostDisplays: noop }, clipboardController: { resetSessionState: noop, cancelPendingPaste: noop },
    clearFileOfferDownloadTimers: noop, resetClipboardFileOffersMuted: noop,
    dismissClipboardFileOffer: noop, resetStickyMods: noop, loadConfig: noop,
  }));
  t.after(() => stream.disposeSession());
  return { stream, state, form };
}

test('disconnect cancels TURN refresh and ignores late callbacks from the old session', async (t) => {
  const { stream, state } = createTestStream(t, { hasTurnRelay: true });
  let signal;
  t.mock.method(globalThis, 'fetch', async (_url, init) => {
    signal = init.signal;
    return new Promise((_, reject) => signal.addEventListener('abort', () => reject(signal.reason)));
  });
  const pending = stream.startStream();
  const old = stream.getSession();
  assert.equal(state.phase.value, 'starting');
  await stream.disconnectStream();
  assert.equal(signal.aborted, true);
  assert.equal((await pending).ok, false);
  old.callbacks.onStreamReady();
  assert.equal(state.phase.value, 'idle');
  assert.equal(stream.getSession(), null);
});

test('stream readiness and background FPS follow host events, including a rejected cap', async (t) => {
  const { stream, state, form } = createTestStream(t);
  t.mock.method(WebRtcStreamSession.prototype, 'connect', async () => ({ negotiated: { fps: 60 } }));
  t.mock.method(StreamInputHandler.prototype, 'attach', () => {});
  t.mock.method(StreamInputHandler.prototype, 'detach', () => {});
  const connected = await stream.startStream();
  assert.equal(connected.ok, true, connected.error);
  const session = stream.getSession();
  assert.equal(state.phase.value, 'waiting');
  session.callbacks.onStateChange('connected');
  assert.equal(state.phase.value, 'streaming');

  const sent = [];
  session.sendControlJson = (msg) => { sent.push(msg); return true; };
  document.visibilityState = 'hidden';
  session.callbacks.onChannelReady('control');
  const caps = () => sent.filter((message) => message.type === 'set_fps_cap').map((msg) => msg.fps);
  assert.deepEqual(caps(), [10]);
  session._handleControlMessage('{"type":"fps_cap","fps":10,"ok":false}');
  session.callbacks.onStreamReady();
  assert.equal(state.phase.value, 'streaming');
  assert.deepEqual(caps(), [10, 10]);

  // Unexpected disconnect followed by reconnect clears the disconnect overlay as soon as
  // signaling succeeds and confirms connected on WebRTC 'connected' without waiting for first frame.
  document.visibilityState = 'visible';
  session.callbacks.onStateChange('failed');
  assert.equal(state.phase.value, 'recovering');
  assert.equal(state.connectionLost.value, true);
  await stream.reconnectStream();
  await new Promise((resolve) => setTimeout(resolve, 0));
  assert.equal(state.phase.value, 'waiting');
  assert.equal(state.connectionLost.value, false);
  const reconnected = stream.getSession();
  reconnected.sendControlJson = (msg) => { sent.push(msg); return true; };
  reconnected.callbacks.onStateChange('connected');
  assert.equal(state.phase.value, 'streaming');
  assert.equal(stream.reconnectState.attempt, 0);
  document.visibilityState = 'hidden';
  reconnected.callbacks.onChannelReady('control');
  reconnected._handleControlMessage('{"type":"fps_cap","fps":10,"ok":true}');
  document.visibilityState = 'visible';
  stream.onVisibilityChange();
  assert.deepEqual(caps().slice(-1), [0]);

  stream.toggleLiveAbr(true);
  assert.ok(!form.enableAbr);
  reconnected._handleControlMessage('{"type":"abr","enabled":true}');
  assert.equal(form.enableAbr, true);

  // When ABR adjusts bitrate below form.bitrateMbps, a failed manual bitrate send rolls back to host-confirmed Mbps.
  form.bitrateMbps = 40;
  reconnected._handleControlMessage('{"type":"bitrate","ok":true,"bitrateKbps":12000,"reason":"abr"}');
  assert.equal(stream.liveBitrateMbps.value, 12);
  reconnected.sendControlJson = () => false;
  stream.liveBitrateMbps.value = 80;
  stream.commitLiveBitrate();
  assert.equal(stream.liveBitrateMbps.value, 12);
  assert.equal(form.bitrateMbps, 40);

  await stream.disconnectStream();
  assert.equal(state.phase.value, 'idle');
});

test('in-stream ICE disconnect error does not emit stale HUD toast and clears previous toasts on recovery/cleanup', async (t) => {
  const toasts = [];
  let clearCount = 0;
  const { stream, state } = createTestStream(t, {
    showHudToast: (msg) => toasts.push(msg),
    clearHudToast: () => { clearCount += 1; },
  });
  t.mock.method(WebRtcStreamSession.prototype, 'connect', async () => ({ negotiated: { fps: 60 } }));
  t.mock.method(StreamInputHandler.prototype, 'attach', () => {});
  t.mock.method(StreamInputHandler.prototype, 'detach', () => {});

  const connected = await stream.startStream();
  assert.equal(connected.ok, true, connected.error);
  const session = stream.getSession();
  session.callbacks.onStateChange('connected');
  assert.equal(state.phase.value, 'streaming');
  assert.equal(clearCount, 1);

  session.callbacks.onError('WebRTC ICE connection failed');
  assert.equal(state.phase.value, 'recovering');
  assert.equal(stream.reconnectState.lastError, 'WebRTC ICE connection failed');
  assert.deepEqual(toasts, []);

  await stream.disconnectStream();
  assert.equal(clearCount, 2);
});

test('fetchWebRtcConfig works without AbortSignal.any/timeout and forwards external abort', async (t) => {
  const { fetchWebRtcConfig } = await import('../../src_assets/common/play/src/webrtc_session.js');
  const prevAny = AbortSignal.any;
  const prevTimeout = AbortSignal.timeout;
  AbortSignal.any = undefined;
  AbortSignal.timeout = undefined;
  t.after(() => {
    AbortSignal.any = prevAny;
    AbortSignal.timeout = prevTimeout;
  });

  let capturedSignal;
  t.mock.method(globalThis, 'fetch', async (_url, init) => {
    capturedSignal = init.signal;
    return new Promise((_, reject) => capturedSignal.addEventListener('abort', () => reject(capturedSignal.reason)));
  });

  const controller = new AbortController();
  const req = fetchWebRtcConfig(controller.signal);
  assert.equal(capturedSignal.aborted, false);
  controller.abort(new Error('cancelled'));
  assert.equal(capturedSignal.aborted, true);
  await assert.rejects(req, /cancelled/);
});

test('waitForIceGathering settles early on usable candidates without waiting full timeout', async () => {
  const createMockPc = () => {
    const listeners = new Map();
    return {
      iceGatheringState: 'gathering',
      addEventListener(type, fn) {
        if (!listeners.has(type)) listeners.set(type, new Set());
        listeners.get(type).add(fn);
      },
      removeEventListener(type, fn) {
        listeners.get(type)?.delete(fn);
      },
      emit(type, event) {
        for (const fn of listeners.get(type) || []) fn(event);
      },
      listenerCount(type) {
        return listeners.get(type)?.size || 0;
      },
    };
  };

  // 1. Direct/LAN mode settles shortly after an IP host candidate arrives
  const lanPc = createMockPc();
  const lanStart = Date.now();
  const lanPromise = waitForIceGathering(lanPc, 1200, { hasExternalIce: false, hasTurn: false, forceRelay: false });
  lanPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:1 1 UDP 2122252543 192.168.1.10 54321 typ host' },
  });
  await lanPromise;
  const lanElapsed = Date.now() - lanStart;
  assert.ok(lanElapsed < 600, `expected early host settle (<600ms), got ${lanElapsed}ms`);
  assert.equal(lanPc.listenerCount('icecandidate'), 0);

  // 2. External STUN mode ignores host-only and settles early after srflx
  const stunPc = createMockPc();
  const stunStart = Date.now();
  const stunPromise = waitForIceGathering(stunPc, 2000, { hasExternalIce: true, hasTurn: false, forceRelay: false });
  stunPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:1 1 UDP 2122252543 192.168.1.10 54321 typ host' },
  });
  await new Promise((r) => setTimeout(r, 40));
  stunPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:2 1 UDP 1686052607 203.0.113.5 60000 typ srflx raddr 192.168.1.10 rport 54321' },
  });
  await stunPromise;
  const stunElapsed = Date.now() - stunStart;
  assert.ok(stunElapsed < 700, `expected early srflx settle (<700ms), got ${stunElapsed}ms`);
  assert.equal(stunPc.listenerCount('icecandidate'), 0);

  // 3. forceRelay ignores host/srflx and settles early only after relay arrives
  const relayPc = createMockPc();
  const relayStart = Date.now();
  const relayPromise = waitForIceGathering(relayPc, 2000, { hasExternalIce: true, hasTurn: true, forceRelay: true });
  relayPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:1 1 UDP 2122252543 192.168.1.10 54321 typ host' },
  });
  relayPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:2 1 UDP 1686052607 203.0.113.5 60000 typ srflx raddr 192.168.1.10 rport 54321' },
  });
  await new Promise((r) => setTimeout(r, 40));
  relayPc.emit('icecandidate', {
    candidate: { candidate: 'candidate:3 1 UDP 41885439 198.51.100.2 49152 typ relay raddr 203.0.113.5 rport 60000' },
  });
  await relayPromise;
  const relayElapsed = Date.now() - relayStart;
  assert.ok(relayElapsed < 700, `expected early relay settle (<700ms), got ${relayElapsed}ms`);
  assert.equal(relayPc.listenerCount('icecandidate'), 0);
});

test('getOrCreateClientId persists stable UUID and buildOfferPayload forwards useVdd, customScreenMode, and enableAdaptiveResolution', () => {
  assert.equal(CLIENT_ID_STORAGE_KEY, 'mizar.play.clientId.v1');
  const backing = new Map();
  const storage = {
    getItem: (k) => (backing.has(k) ? backing.get(k) : null),
    setItem: (k, v) => backing.set(k, String(v)),
  };

  // Legacy Lumen clientId key must be ignored; Mizar generates a fresh identity under its own key.
  backing.set('lumen.play.clientId.v1', 'legacy-lumen-id');
  const first = getOrCreateClientId(storage);
  assert.notEqual(first, 'legacy-lumen-id');
  assert.match(first, /^[A-Za-z0-9_-]{8,64}$/);
  assert.equal(backing.get(CLIENT_ID_STORAGE_KEY), first);

  const second = getOrCreateClientId(storage);
  assert.equal(second, first);

  // Corrupt stored value is replaced with a fresh valid clientId.
  backing.set(CLIENT_ID_STORAGE_KEY, '../bad id!');
  const repaired = getOrCreateClientId(storage);
  assert.match(repaired, /^[A-Za-z0-9_-]{8,64}$/);
  assert.notEqual(repaired, '../bad id!');

  // Throwing storage falls back cleanly to stable in-memory clientId.
  const throwingStorage = {
    getItem() {
      throw new Error('SecurityError');
    },
    setItem() {},
  };
  const mem1 = getOrCreateClientId(throwingStorage);
  const mem2 = getOrCreateClientId(throwingStorage);
  assert.match(mem1, /^[A-Za-z0-9_-]{8,64}$/);
  assert.equal(mem2, mem1);

  const payload = buildOfferPayload(
    {
      width: 2560,
      height: 1440,
      fps: 120,
      bitrateKbps: 40000,
      scale: 1,
      codec: 'hevc',
      appid: 0,
      useVdd: true,
      customScreenMode: 3,
      enableClipboard: true,
      enableAdaptiveResolution: true,
    },
    'v=0...',
    { micActive: false, effectiveForceRelay: false, clientId: first }
  );
  assert.equal(payload.clientId, first);
  assert.equal(payload.useVdd, true);
  assert.equal(payload.customScreenMode, 3);
  assert.equal(payload.enableAdaptiveResolution, true);

  const fallbackPayload = buildOfferPayload({ customScreenMode: 99 }, 'v=0...', { clientId: 'bad!' });
  assert.equal(fallbackPayload.useVdd, false);
  assert.equal(fallbackPayload.customScreenMode, -1);
  assert.equal(fallbackPayload.enableAdaptiveResolution, false);
  assert.match(fallbackPayload.clientId, /^[A-Za-z0-9_-]{8,64}$/);
});

test('normalizeServerCapabilities respects explicit capabilities and falls back safely on legacy configs', () => {
  const defaultVideoCaps = {
    displayP3: true,
    hdr: false,
    tenBit: { h264: false, hevc: false, av1: false },
    yuv444: { h264: false, hevc: false, av1: false },
    tenBitYuv444: { h264: false, hevc: false, av1: false },
    maxFps: 500,
    minBitrateKbps: 1000,
    maxBitrateKbps: 500000,
  };
  // Explicit capabilities from new backend (Windows)
  assert.deepEqual(
    normalizeServerCapabilities({
      platform: 'windows',
      micEnabled: true,
      clipboardEnabled: true,
      capabilities: {
        hidpiScale: true,
        localCursor: false,
        adaptiveResolution: false,
        virtualDisplay: true,
        mic: true,
        clipboard: false,
        fileTransfer: true,
        canConfigureUploadDir: true,
      },
    }),
    {
      hidpiScale: true,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: true,
      mic: true,
      clipboard: false,
      fileTransfer: true,
      canConfigureUploadDir: true,
      ...defaultVideoCaps,
      displayP3: false,
    }
  );

  // Legacy Mac backend without platform or capabilities
  assert.deepEqual(
    normalizeServerCapabilities({
      micEnabled: false,
      clipboardEnabled: true,
    }),
    {
      hidpiScale: true,
      localCursor: true,
      adaptiveResolution: true,
      virtualDisplay: false,
      mic: false,
      clipboard: true,
      fileTransfer: true,
      canConfigureUploadDir: false,
      ...defaultVideoCaps,
    }
  );

  // Legacy Windows backend with platform only
  assert.deepEqual(
    normalizeServerCapabilities({
      platform: 'windows',
      micEnabled: true,
      clipboardEnabled: false,
    }),
    {
      hidpiScale: true,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: true,
      mic: true,
      clipboard: false,
      fileTransfer: true,
      canConfigureUploadDir: false,
      ...defaultVideoCaps,
      displayP3: false,
    }
  );

  // Linux fallback without explicit capabilities
  assert.deepEqual(
    normalizeServerCapabilities({
      platform: 'linux',
    }),
    {
      hidpiScale: false,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: false,
      mic: false,
      clipboard: false,
      fileTransfer: true,
      canConfigureUploadDir: false,
      ...defaultVideoCaps,
      displayP3: false,
    }
  );

  // Minimal modern host declaring an empty capabilities object must fail closed on optional features
  // even if legacy top-level flags are set.
  assert.deepEqual(
    normalizeServerCapabilities({
      micEnabled: true,
      clipboardEnabled: true,
      fileTransferEnabled: true,
      capabilities: {},
    }),
    {
      hidpiScale: false,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: false,
      mic: false,
      clipboard: false,
      fileTransfer: false,
      canConfigureUploadDir: false,
      ...defaultVideoCaps,
      displayP3: false,
    }
  );

  // Explicit capabilities enforce host bitrate/FPS limits and override legacy top-level flags
  assert.deepEqual(
    normalizeServerCapabilities({
      platform: 'macos',
      fileTransferEnabled: true,
      capabilities: {
        fileTransfer: false,
        maxFps: 240,
        minBitrateKbps: 2000,
        maxBitrateKbps: 80000,
      },
    }),
    {
      hidpiScale: false,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: false,
      mic: false,
      clipboard: false,
      fileTransfer: false,
      canConfigureUploadDir: false,
      ...defaultVideoCaps,
      displayP3: false,
      maxFps: 240,
      minBitrateKbps: 2000,
      maxBitrateKbps: 80000,
    }
  );
});

test('resolveHostStreamLimits and buildConnectOptions enforce host bitrate and FPS ceilings', () => {
  const serverConfig = {
    codecs: ['h264', 'hevc'],
    capabilities: normalizeServerCapabilities({
      capabilities: {
        maxFps: 120,
        minBitrateKbps: 2500,
        maxBitrateKbps: 50000,
      },
    }),
  };

  assert.deepEqual(resolveHostStreamLimits(serverConfig), {
    minBitrateMbps: 3,
    maxBitrateMbps: 50,
    maxFps: 120,
  });

  const highForm = {
    ...createDefaultPlayForm(),
    fps: 300,
    bitrateMbps: 200,
  };
  const highBuilt = buildConnectOptions(highForm, serverConfig, {
    width: 1920,
    height: 1080,
    iceServers: [],
    hasTurnRelay: false,
  });
  assert.equal(highBuilt.bitrateMbps, 50);
  assert.equal(highBuilt.options.bitrateKbps, 50000);
  assert.equal(highBuilt.options.fps, 120);

  const lowForm = {
    ...createDefaultPlayForm(),
    fps: 60,
    bitrateMbps: 1,
  };
  const lowBuilt = buildConnectOptions(lowForm, serverConfig, {
    width: 1920,
    height: 1080,
    iceServers: [],
    hasTurnRelay: false,
  });
  assert.equal(lowBuilt.bitrateMbps, 3);
  assert.equal(lowBuilt.options.bitrateKbps, 3000);

  // Saved form values exceeding tighter host limits clamp cleanly when capabilities arrive.
  const clampedHigh = { ...createDefaultPlayForm(), fps: 144, bitrateMbps: 100 };
  clampFormToHostLimits(clampedHigh, serverConfig);
  assert.equal(clampedHigh.fps, 120);
  assert.equal(clampedHigh.bitrateMbps, 50);

  const clampedLow = { ...createDefaultPlayForm(), fps: 60, bitrateMbps: 1 };
  clampFormToHostLimits(clampedLow, serverConfig);
  assert.equal(clampedLow.fps, 60);
  assert.equal(clampedLow.bitrateMbps, 3);

  // Boolean capability values must not coerce via Number(true)=1 into bogus low ceilings.
  const boolCaps = normalizeServerCapabilities({
    capabilities: {
      maxFps: true,
      minBitrateKbps: false,
      maxBitrateKbps: true,
    },
  });
  assert.equal(boolCaps.maxFps, 500);
  assert.equal(boolCaps.minBitrateKbps, 1000);
  assert.equal(boolCaps.maxBitrateKbps, 500000);
  assert.deepEqual(resolveHostStreamLimits({ capabilities: { maxFps: true, minBitrateKbps: true, maxBitrateKbps: true } }), {
    minBitrateMbps: 1,
    maxBitrateMbps: 500,
    maxFps: 500,
  });
});

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..', '..');
const PLAY_DIR = fs.existsSync(path.join(REPO_ROOT, 'src_assets/common/play/src'))
  ? path.join(REPO_ROOT, 'src_assets/common/play/src')
  : path.join(REPO_ROOT, 'src_assets/common/play/src');
const LOCALE_DIR = fs.existsSync(path.join(REPO_ROOT, 'src_assets/common/play/src/locale'))
  ? path.join(REPO_ROOT, 'src_assets/common/play/src/locale')
  : path.join(REPO_ROOT, 'src_assets/common/assets/web/public/assets/locale');

test('all play.* i18n keys referenced in web/play exist in both en.json and zh.json', () => {
  const playFiles = fs.readdirSync(PLAY_DIR).filter((f) => /\.(vue|js)$/.test(f));
  const referencedKeys = new Set();
  const keyRe = /['"](play\.[a-zA-Z0-9_]+)['"]/g;
  for (const file of playFiles) {
    const content = fs.readFileSync(path.join(PLAY_DIR, file), 'utf8');
    for (const match of content.matchAll(keyRe)) {
      referencedKeys.add(match[1]);
    }
  }
  assert.ok(referencedKeys.size > 300, `expected >300 play.* keys, found ${referencedKeys.size}`);

  const en = JSON.parse(fs.readFileSync(path.join(LOCALE_DIR, 'en.json'), 'utf8'));
  const zh = JSON.parse(fs.readFileSync(path.join(LOCALE_DIR, 'zh.json'), 'utf8'));
  const enPlay = en.play || {};
  const zhPlay = zh.play || {};

  const missingEn = [...referencedKeys].filter((k) => !(k.slice(5) in enPlay)).sort();
  const missingZh = [...referencedKeys].filter((k) => !(k.slice(5) in zhPlay)).sort();
  assert.deepEqual(missingEn, [], `missing keys in en.json: ${missingEn.join(', ')}`);
  assert.deepEqual(missingZh, [], `missing keys in zh.json: ${missingZh.join(', ')}`);

  const onlyEn = Object.keys(enPlay).filter((k) => !(k in zhPlay)).sort();
  const onlyZh = Object.keys(zhPlay).filter((k) => !(k in enPlay)).sort();
  assert.deepEqual(onlyEn, [], `keys only in en.json play: ${onlyEn.join(', ')}`);
  assert.deepEqual(onlyZh, [], `keys only in zh.json play: ${onlyZh.join(', ')}`);
});

test('PlayApp.vue wires upgraded HUD, QuickSettings toolbar tab, CustomButtons viewport, and portrait split layout', () => {
  const playAppSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayApp.vue'), 'utf8');

  // HUD config & orientation-aware position wiring
  assert.match(playAppSrc, /loadHudConfig\(undefined,\s*\{\s*isTouch:\s*isCoarsePointer\s*\}\)/);
  assert.match(playAppSrc, /loadHudPosition\(\{\s*orientation:\s*initialOri\s*\}\)/);
  assert.match(playAppSrc, /saveHudPosition\(hudPos,\s*\{\s*orientation\s*\}\)/);

  // PlayHudBar new props & emits
  for (const token of [
    ':has-active-mic="hasActiveMic"',
    ':mic-muted="micMuted"',
    ':custom-buttons-state="customButtonsState"',
    ':is-coarse-pointer="isCoarsePointer"',
    'v-model:live-bitrate-mbps="liveBitrateMbps"',
    '@volume-change="onVolumeChange"',
    '@toggle-mic-mute="toggleMicMute"',
    '@commit-live-bitrate="commitLiveBitrate"',
    '@toggle-live-abr="toggleLiveAbr"',
    '@toggle-live-adaptive-resolution="toggleLiveAdaptiveResolution"',
    '@select-touch-mode="selectTouchMode"',
    '@select-custom-profile="selectCustomProfile"',
  ]) {
    assert.ok(playAppSrc.includes(token), `PlayApp.vue missing PlayHudBar binding: ${token}`);
  }

  // PlayQuickSettingsDrawer emits & streaming toolbar tab routing
  assert.ok(playAppSrc.includes('ref="quickDrawerRef"'));
  assert.ok(playAppSrc.includes('@request-idr="requestIdr"'));
  assert.ok(playAppSrc.includes('@reset-hud-defaults="resetHudConfig"'));
  assert.match(playAppSrc, /quickDrawerRef\.value\?\.setActiveTab\?\.\('toolbar'\)/);

  // CustomButtonsOverlay viewport-size prop
  assert.ok(playAppSrc.includes(':viewport-size="windowSize"'));

  // Portrait split control-zone wiring
  assert.ok(playAppSrc.includes("'play-stage-portrait-split': isPortraitSplitActive"));
  const viewportSrc = fs.readFileSync(path.join(PLAY_DIR, 'use_stage_viewport.js'), 'utf8');
  assert.match(viewportSrc, /form\.portraitSplitLayout/);
  assert.ok(playAppSrc.includes('.play-stage-portrait-split .play-viewport'));
});

test('StreamInputHandler preserves accurate direct mapping on top-aligned portrait split video and accepts lower-zone trackpad gestures', () => {
  const motionSent = [];
  const controlSent = [];
  // Simulate 390x844 portrait screen with top-aligned 16:9 video at y=52..271
  const handler = new StreamInputHandler({
    targetEl: {},
    videoEl: {
      videoWidth: 1920,
      videoHeight: 1080,
      getBoundingClientRect: () => ({ left: 0, top: 52, width: 390, height: 219.375 }),
    },
    session: {
      sendMotionBinary: (b) => motionSent.push(b),
      sendControlBinary: (b) => controlSent.push(b),
    },
    options: { touchMode: 'trackpad' },
  });

  // Direct/absolute coordinate mapping at center of top-aligned video (y = 52 + 219.375/2 = 161.6875)
  const center = handler._clientToNormalized(195, 52 + 219.375 / 2);
  assert.ok(Math.abs(center.normX - 0.5) < 1e-4, `expected normX=0.5, got ${center.normX}`);
  assert.ok(Math.abs(center.normY - 0.5) < 1e-4, `expected normY=0.5, got ${center.normY}`);

  // Top edge of video maps to normY=0
  const topEdge = handler._clientToNormalized(0, 52);
  assert.equal(topEdge.normX, 0);
  assert.equal(topEdge.normY, 0);

  // Lower dark control zone (y=600, well below video bottom y=271) still drives trackpad relative motion
  const makeTouch = (type, pts) => ({
    type,
    target: {},
    preventDefault() {},
    touches: pts,
    changedTouches: pts,
  });
  handler._handleTouchStart(makeTouch('touchstart', [{ identifier: 1, clientX: 150, clientY: 600, target: {} }]));
  handler._handleTouchMove(makeTouch('touchmove', [{ identifier: 1, clientX: 210, clientY: 640, target: {} }]));
  handler._handleTouchEnd(makeTouch('touchend', []));
  assert.ok(motionSent.length > 0, 'expected trackpad motion packets from lower portrait control zone');
});

test('PlayHudBar floats attachments out-of-flow for bottom flip-up and CustomButtonsToolbar clears mobile HUD pill', () => {
  const hudSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayHudBar.vue'), 'utf8');
  assert.ok(hudSrc.includes('class="play-hud-attachments"'), 'HUD secondary attachments should be wrapped out-of-flow');
  assert.match(
    hudSrc,
    /\.play-hud-attachments\s*\{[\s\S]*?position:\s*absolute;[\s\S]*?top:\s*calc\(100%\s*\+\s*6px\);/,
    'HUD attachments must be absolutely positioned below the pill by default'
  );
  assert.match(
    hudSrc,
    /\.play-hud-attachments\.play-hud-attachments-up\s*\{[\s\S]*?top:\s*auto;[\s\S]*?bottom:\s*calc\(100%\s*\+\s*6px\);/,
    'Bottom-anchored HUD attachments must flip upward via bottom: calc(100% + 6px)'
  );
  assert.doesNotMatch(
    hudSrc,
    /\.play-hud-wrapper-bottom\s*\{\s*flex-direction:\s*column-reverse;/,
    'play-hud-wrapper-bottom must not flex-reverse the wrapper and push the pill off-screen'
  );

  const editorSrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsEditor.vue'), 'utf8');
  assert.match(
    editorSrc,
    /@media\s*\(max-width:\s*768px\)\s*\{[\s\S]*?\.cb-editor-window\s*\{[\s\S]*?top:\s*max\(60px,\s*calc\(env\(safe-area-inset-top\)\s*\+\s*52px\)\);/,
    'Mobile .cb-editor-window must clear the 45px mobile HUD pill cleanly'
  );
  assert.ok(
    !editorSrc.includes('cb-top-toolbar') && !editorSrc.includes('cb-context-bar'),
    'CustomButtonsEditor must consolidate all controls into one unified window without stacked top toolbars'
  );
  assert.match(
    editorSrc,
    /\.cb-editor-window-dodging\s*\{[\s\S]*?pointer-events:\s*none;/,
    'CustomButtonsEditor must become click-through while dragging/resizing canvas buttons'
  );
  assert.ok(
    editorSrc.includes('cb-sheet-dock-top') && editorSrc.includes('cb-side-dock-left'),
    'CustomButtonsEditor must support top/bottom portrait docking and left/right landscape docking'
  );
});

test('Custom buttons editor and streaming stage block accidental browser page zoom', () => {
  const overlaySrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsOverlay.vue'), 'utf8');
  assert.match(
    overlaySrc,
    /\.cb-edit-backdrop\s*\{[\s\S]*?touch-action:\s*none;/,
    '.cb-edit-backdrop must disable browser pinch/double-tap zoom via touch-action: none'
  );

  const sharedCss = fs.readFileSync(path.join(PLAY_DIR, 'custom_buttons_ui.css'), 'utf8');
  assert.match(
    sharedCss,
    /@media\s*\(max-width:\s*768px\),\s*\(pointer:\s*coarse\)\s*\{[\s\S]*?\.cb-select,\s*\.cb-input\s*\{[\s\S]*?font-size:\s*16px;/,
    'Touch-device .cb-input and .cb-select must use font-size >= 16px to prevent iOS focus auto-zoom'
  );

  const modalSrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsTransferModal.vue'), 'utf8');
  assert.ok(
    !modalSrc.includes('cb-modal-backdrop'),
    'CustomButtonsTransferModal must render inline inside the unified editor window without a separate backdrop modal'
  );
  assert.match(
    modalSrc,
    /@media\s*\(max-width:\s*768px\),\s*\(pointer:\s*coarse\)\s*\{[\s\S]*?\.cb-textarea\s*\{[\s\S]*?font-size:\s*16px;/,
    'Touch-device .cb-textarea must use font-size >= 16px to prevent iOS focus auto-zoom'
  );

  const viewportSrc = fs.readFileSync(path.join(PLAY_DIR, 'use_stage_viewport.js'), 'utf8');
  assert.ok(
    viewportSrc.includes("addEventListener('gesturestart', onGesture, { passive: false, signal })"),
    'useStageViewport must block Safari gesturestart zoom during streaming with AbortController cleanup'
  );
  assert.ok(
    viewportSrc.includes("addEventListener('touchmove', onMultiTouchMove, { passive: false, signal })"),
    'useStageViewport must block multi-touch browser pinch zoom during streaming with AbortController cleanup'
  );
  assert.ok(
    viewportSrc.includes("addEventListener('wheel', onPinchWheel, { passive: false, signal })"),
    'useStageViewport must block ctrl+wheel trackpad pinch zoom during streaming with AbortController cleanup'
  );
  assert.ok(
    viewportSrc.includes("viewportMeta.setAttribute('content', buildStreamingViewportContent(") &&
      viewportSrc.includes("viewportMeta.setAttribute('content', defaultViewportContent)"),
    'useStageViewport must lock viewport meta while streaming and restore on disconnect'
  );
  const indexHtmlPath = path.join(PLAY_DIR, '..', 'index.html');
  const indexHtmlSrc = fs.readFileSync(indexHtmlPath, 'utf8');
  const viewportTags = indexHtmlSrc.match(/<meta\s+name="viewport"/gi) || [];
  assert.equal(viewportTags.length, 1, 'SPA index.html must contain exactly one viewport meta tag');
  assert.ok(
    indexHtmlSrc.includes('viewport-fit=cover') && indexHtmlSrc.includes('black-translucent'),
    'SPA index.html must enforce viewport-fit=cover + black-translucent'
  );
});

test('Switcher micro-bar forces visible cursor across non-button gaps and isolates mousemove/wheel', () => {
  const overlaySrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsOverlay.vue'), 'utf8');
  assert.match(
    overlaySrc,
    /\.cb-switcher-bar\s*\{[\s\S]*?cursor:\s*default\s*!important;/,
    '.cb-switcher-bar must override .play-stage.play-hide-cursor with cursor: default !important'
  );
  assert.match(
    overlaySrc,
    /\.cb-sw-btn\s*\{[\s\S]*?cursor:\s*pointer\s*!important;/,
    '.cb-sw-btn must set cursor: pointer !important'
  );
  assert.ok(
    overlaySrc.includes('@mousemove.stop'),
    'Switcher bar and buttons must stop mousemove propagation so hovering them does not drift remote Alt+Tab selection'
  );
  assert.ok(
    overlaySrc.includes("addEventListener('wheel', onWindowWheelCapture, { capture: true, passive: false })"),
    'Active switcher must capture wheel events for scrolling through windows'
  );
});

test('WebRtcStreamSession deduplicates jitterBufferTarget writes and isolates muted audio tracks', () => {
  const session = new WebRtcStreamSession();
  const writes = [];
  const receiver = {
    get jitterBufferTarget() {
      return this._jb;
    },
    set jitterBufferTarget(v) {
      this._jb = v;
      writes.push(['jb', v]);
    },
    get playoutDelayHint() {
      return this._pd;
    },
    set playoutDelayHint(v) {
      this._pd = v;
      writes.push(['pd', v]);
    },
  };

  assert.equal(session._applyVideoJitterBufferTarget(receiver, 0), true);
  // Repeating the same target must be a no-op (prevents 1Hz receiver churn during clean playback)
  assert.equal(session._applyVideoJitterBufferTarget(receiver, 0), false);
  assert.deepEqual(writes, [['jb', 0]]);

  // Changing target applies once via jitterBufferTarget without duplicating playoutDelayHint
  assert.equal(session._applyVideoJitterBufferTarget(receiver, 20), true);
  assert.deepEqual(writes, [
    ['jb', 0],
    ['jb', 20],
  ]);

  // Legacy receiver without jitterBufferTarget falls back to playoutDelayHint
  const legacyWrites = [];
  const legacyReceiver = {
    set playoutDelayHint(v) {
      legacyWrites.push(v);
    },
  };
  session.lastAppliedJitterTargetMs = null;
  assert.equal(session._applyVideoJitterBufferTarget(legacyReceiver, 20), true);
  assert.equal(session._applyVideoJitterBufferTarget(legacyReceiver, 20), false);
  assert.deepEqual(legacyWrites, [0.02]);

  // Muted audio track isolation: detach when muted, re-attach on unmute
  const attachedTracks = [];
  const audioTrack = { id: 'audio-1', kind: 'audio', readyState: 'live' };
  session.videoEl = { muted: true };
  session.remoteStream = {
    getTracks: () => attachedTracks,
    addTrack: (t) => attachedTracks.push(t),
    removeTrack: (t) => {
      const idx = attachedTracks.indexOf(t);
      if (idx >= 0) attachedTracks.splice(idx, 1);
    },
  };
  session.remoteAudioTrack = audioTrack;

  session.setAudioMuted(true);
  assert.equal(session.videoEl.muted, true);
  assert.equal(attachedTracks.length, 0);

  session.setAudioMuted(false);
  assert.equal(session.videoEl.muted, false);
  assert.deepEqual(attachedTracks, [audioTrack]);

  session.setAudioMuted(true);
  assert.equal(session.videoEl.muted, true);
  assert.equal(attachedTracks.length, 0);
});

test('First displayed frame confirms startup even if control opens later; disconnect cancels it', async () => {
  for (const frameFirst of [true, false]) {
    let ready = 0;
    const session = new WebRtcStreamSession({ onStreamReady: () => ready++ });
    let render;
    const sent = [];
    session.closed = false;
    session.remoteStream = {};
    session.videoEl = { requestVideoFrameCallback(cb) { render = cb; return 3; } };
    session.controlChannel = { readyState: 'connecting', close() {} };
    session.sendControlJson = (msg) => sent.push(msg.type);
    session._watchFirstFrame();
    if (frameFirst) render();
    assert.deepEqual(sent, []);
    assert.equal(ready, 0);
    session.controlChannel.readyState = 'open';
    session._confirmFirstFrame();
    if (!frameFirst) render();
    assert.deepEqual(sent, ['first_frame']);
    assert.equal(ready, 1);
    await session.disconnect({ notifyServer: false });
    render();
    assert.deepEqual(sent, ['first_frame']);
  }
});

test('WebRtcStreamSession syncs runtime jitterMode and avoids idle telemetry interval doubling', async () => {
  const session = new WebRtcStreamSession();
  const jitterWrites = [];
  const videoReceiver = {
    track: { kind: 'video' },
    set jitterBufferTarget(v) {
      this._jb = v;
      jitterWrites.push(v);
    },
    get jitterBufferTarget() {
      return this._jb;
    },
  };
  const sentControl = [];
  session.pc = {
    getReceivers: () => [videoReceiver],
    getStats: async () => new Map(),
  };
  session.sendControlJson = (msg) => {
    sentControl.push(msg);
    return true;
  };

  // Switching to idle ultra mode sets 5s polling interval.
  session.setStatsPollingMode({ uiVisible: false, abrActive: false, jitterMode: 'ultra' });
  assert.equal(session.jitterMode, 'ultra');
  assert.equal(session.statsIntervalMs, 5000);

  // Runtime switch to balanced updates session.jitterMode, applies 20ms target immediately, and keeps 5s idle polling.
  session.setStatsPollingMode({ jitterMode: 'balanced' });
  assert.equal(session.jitterMode, 'balanced');
  assert.equal(session.statsIntervalMs, 5000);
  assert.deepEqual(jitterWrites, [20]);
  session._startStatsLoop();
  assert.equal(session.statsIntervalMs, 5000);
  session._stopStatsLoop();

  // Switching back to ultra via setStatsPollingMode applies 0ms target and returns to 5s idle polling.
  session.setStatsPollingMode({ uiVisible: false, abrActive: false, jitterMode: 'ultra' });
  assert.equal(session.jitterMode, 'ultra');
  assert.equal(session.statsIntervalMs, 5000);
  assert.deepEqual(jitterWrites, [20, 0]);

  // Idle 5s polling must send telemetry on every tick even with negative timer jitter (e.g. 4990ms elapsed).
  const statsSentCount = () => sentControl.filter((m) => m.type === 'stats').length;
  assert.deepEqual(
    sentControl.filter((m) => m.type === 'set_jitter_mode').map((m) => m.mode),
    ['balanced', 'ultra']
  );
  const origPerfNow = performance.now.bind(performance);
  let fakeNow = 10_000;
  performance.now = () => fakeNow;
  try {
    await session._pollStats();
    assert.equal(statsSentCount(), 1);

    fakeNow += 4990;
    await session._pollStats();
    assert.equal(statsSentCount(), 2, 'idle 5s poll with slight negative jitter must not skip to 10s');

    // Active 1s polling without ABR throttles telemetry to ~5s with jitter tolerance.
    session.setStatsPollingMode({ uiVisible: true, abrActive: false, jitterMode: 'ultra' });
    assert.equal(session.statsIntervalMs, 1000);
    fakeNow += 2000;
    await session._pollStats();
    assert.equal(statsSentCount(), 2, 'active non-ABR telemetry should stay throttled before ~5s');

    fakeNow += 2800; // total 4800ms since last telemetry (within 250ms jitter tolerance)
    await session._pollStats();
    assert.equal(statsSentCount(), 3, 'active non-ABR telemetry should fire within 250ms jitter tolerance of 5s');
  } finally {
    performance.now = origPerfNow;
  }
});

test('WebRtcStreamSession ResizeObserver updates _cachedVideoRect from getBoundingClientRect coordinate space', () => {
  const prevResizeObserver = globalThis.ResizeObserver;
  let observerCb = null;
  let rect = { width: 1280, height: 720 };

  globalThis.ResizeObserver = class MockResizeObserver {
    constructor(cb) {
      observerCb = cb;
    }
    observe() {}
    disconnect() {}
  };

  try {
    const session = new WebRtcStreamSession();
    const videoEl = {
      getBoundingClientRect: () => rect,
    };
    session.videoEl = videoEl;
    session._attachVideoResizeObserver(videoEl);
    assert.deepEqual(session._cachedVideoRect, { width: 1280, height: 720 });

    // Even if ResizeObserver reports an untransformed contentRect, _cachedVideoRect must track getBoundingClientRect().
    rect = { width: 1920, height: 1080 };
    observerCb([{ contentRect: { width: 640, height: 360 } }]);
    assert.deepEqual(session._cachedVideoRect, { width: 1920, height: 1080 });
    session._detachVideoPlaybackListeners();
  } finally {
    if (prevResizeObserver === undefined) delete globalThis.ResizeObserver;
    else globalThis.ResizeObserver = prevResizeObserver;
  }
});

test('Play overlay architecture uses a single stacking root, pointer-events pass-through, and gated custom button listeners', () => {
  const playAppSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayApp.vue'), 'utf8');
  const viewportBaseMatch = playAppSrc.match(/\.play-viewport\s*\{([^}]*)\}/);
  assert.ok(viewportBaseMatch, '.play-viewport rule must exist');
  assert.match(viewportBaseMatch[1], /z-index:\s*0;/);
  assert.equal(
    /isolation:\s*isolate/.test(viewportBaseMatch[1]),
    false,
    '.play-viewport base rule must not apply isolation: isolate on desktop Chromium'
  );
  assert.match(playAppSrc, /\.play-viewport\.play-viewport-safari\s*\{[^}]*isolation:\s*isolate;/);
  assert.match(
    playAppSrc,
    /@supports\s*\(-webkit-touch-callout:\s*none\)\s*\{\s*\.play-viewport\s*\{[^}]*isolation:\s*isolate;/
  );
  const overlayBaseMatch = playAppSrc.match(/\.play-overlay-root\s*\{([^}]*)\}/);
  assert.ok(overlayBaseMatch, '.play-overlay-root rule must exist');
  assert.match(overlayBaseMatch[1], /position:\s*fixed;/);
  assert.match(overlayBaseMatch[1], /inset:\s*0;/);
  assert.match(overlayBaseMatch[1], /z-index:\s*1;/);
  assert.match(overlayBaseMatch[1], /pointer-events:\s*none;/);
  assert.equal(
    /translateZ\(0\)/.test(overlayBaseMatch[1]),
    false,
    '.play-overlay-root base rule must not unconditionally promote a full-screen 3D layer on desktop Chromium'
  );
  assert.match(
    playAppSrc,
    /\.play-overlay-root\.play-overlay-root-safari\s*\{[^}]*transform:\s*translateZ\(0\);/
  );
  assert.match(
    playAppSrc,
    /@supports\s*\(-webkit-touch-callout:\s*none\)\s*\{\s*\.play-overlay-root\s*\{[^}]*transform:\s*translateZ\(0\);/
  );
  assert.ok(playAppSrc.includes('class="play-overlay-root"'));
  assert.ok(playAppSrc.includes('play-overlay-root-safari'));
  assert.ok(playAppSrc.includes('disablepictureinpicture'));
  assert.ok(playAppSrc.includes('disableremoteplayback'));
  const streamSrc = fs.readFileSync(path.join(PLAY_DIR, 'use_stream_session.js'), 'utf8');
  assert.ok(streamSrc.includes('hudEdgeHidden.value = false;'));

  const drawerSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayDrawer.vue'), 'utf8');
  assert.match(drawerSrc, /\.play-shell-drawer\s*\{[\s\S]*?pointer-events:\s*auto;/);

  const statusSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayStatusOverlays.vue'), 'utf8');
  assert.match(statusSrc, /\.play-reconnect-backdrop\s*\{[\s\S]*?pointer-events:\s*auto;/);

  const cbSrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsOverlay.vue'), 'utf8');
  assert.ok(cbSrc.includes('attachGlobalListeners'), 'CustomButtonsOverlay must dynamically attach global listeners');
  assert.ok(cbSrc.includes('detachGlobalListeners'), 'CustomButtonsOverlay must dynamically detach global listeners');
  assert.ok(!cbSrc.includes('onMounted('), 'CustomButtonsOverlay should gate listeners & edit init via immediate watchers');

  // Verify scattered translate3d/translateZ(0) band-aids have been removed from overlay subcomponents.
  for (const file of [
    'PlayHudBar.vue',
    'PlayHudPopovers.vue',
    'CustomButtonsOverlay.vue',
    'CustomButtonsEditor.vue',
    'CustomButtonsInspector.vue',
    'CustomButtonsPaletteDrawer.vue',
    'CustomButtonsProfilePanel.vue',
    'custom_buttons_layout.js',
  ]) {
    const src = fs.readFileSync(path.join(PLAY_DIR, file), 'utf8');
    assert.equal(/translate3d\(|translateZ\(0\)/.test(src), false, `${file} should not contain scattered 3D layer band-aids`);
  }
});

test('preferVideoCodec orders AV1/HEVC/H264 ahead of video/rtx and rest across all codec modes', () => {
  const prevReceiver = globalThis.RTCRtpReceiver;
  const sampleCodecs = [
    { mimeType: 'video/VP8', clockRate: 90000 },
    { mimeType: 'video/rtx', clockRate: 90000, sdpFmtpLine: 'apt=96' },
    { mimeType: 'video/H264', clockRate: 90000, sdpFmtpLine: 'profile-level-id=42e01f' },
    { mimeType: 'video/rtx', clockRate: 90000, sdpFmtpLine: 'apt=102' },
    { mimeType: 'video/AV1', clockRate: 90000 },
    { mimeType: 'video/H265', clockRate: 90000 },
    { mimeType: 'video/hevc', clockRate: 90000 },
    { mimeType: 'video/VP9', clockRate: 90000 },
  ];

  globalThis.RTCRtpReceiver = {
    getCapabilities(kind) {
      assert.equal(kind, 'video');
      return { codecs: sampleCodecs };
    },
  };

  try {
    const captureOrder = (requestedCodec) => {
      let applied = null;
      const transceiver = {
        setCodecPreferences(list) {
          applied = list.map((c) => c.mimeType.toLowerCase());
        },
      };
      preferVideoCodec(transceiver, requestedCodec);
      return applied;
    };

    const av1Order = captureOrder('av1');
    assert.deepEqual(av1Order, [
      'video/av1',
      'video/h265',
      'video/hevc',
      'video/h264',
      'video/rtx',
      'video/rtx',
      'video/vp8',
      'video/vp9',
    ]);
    assert.ok(av1Order.indexOf('video/av1') < av1Order.indexOf('video/rtx'));

    const hevcOrder = captureOrder('hevc');
    assert.deepEqual(hevcOrder, [
      'video/h265',
      'video/hevc',
      'video/h264',
      'video/av1',
      'video/rtx',
      'video/rtx',
      'video/vp8',
      'video/vp9',
    ]);
    assert.ok(hevcOrder.indexOf('video/av1') < hevcOrder.indexOf('video/rtx'));

    const h264Order = captureOrder('h264');
    assert.deepEqual(h264Order, [
      'video/h264',
      'video/h265',
      'video/hevc',
      'video/av1',
      'video/rtx',
      'video/rtx',
      'video/vp8',
      'video/vp9',
    ]);
    assert.ok(h264Order.indexOf('video/av1') < h264Order.indexOf('video/rtx'));

    for (const autoCodec of ['auto', undefined, '', 'unknown']) {
      const autoOrder = captureOrder(autoCodec);
      assert.deepEqual(autoOrder, [
        'video/h265',
        'video/hevc',
        'video/av1',
        'video/h264',
        'video/rtx',
        'video/rtx',
        'video/vp8',
        'video/vp9',
      ]);
      assert.ok(autoOrder.indexOf('video/av1') < autoOrder.indexOf('video/rtx'));
    }
  } finally {
    if (prevReceiver === undefined) delete globalThis.RTCRtpReceiver;
    else globalThis.RTCRtpReceiver = prevReceiver;
  }
});

test('WebRtcStreamSession detects decoder stalls inside single _pollStats loop with preconditions, static desktop safety, and 2000ms cooldown', async () => {
  const prevDoc = globalThis.document;
  const origPerfNow = performance.now.bind(performance);
  let fakeNow = 1000;
  performance.now = () => fakeNow;

  const mockDoc = { visibilityState: 'visible' };
  globalThis.document = mockDoc;

  const session = new WebRtcStreamSession();
  const sentControl = [];
  let packets = 100;
  let frames = 10;
  let rvfcCalls = 0;

  try {
    session.closed = false;
    session.remoteStream = {};
    session.videoEl = {
      paused: false,
      requestVideoFrameCallback(cb) {
        rvfcCalls += 1;
        session._testFirstCb = cb;
        return rvfcCalls;
      },
      cancelVideoFrameCallback() {},
    };
    session.pc = {
      connectionState: 'connected',
      iceConnectionState: 'connected',
      async getStats() {
        return new Map([
          [
            'v',
            {
              type: 'inbound-rtp',
              kind: 'video',
              timestamp: fakeNow,
              packetsReceived: packets,
              framesDecoded: frames,
              bytesReceived: packets * 1200,
            },
          ],
        ]);
      },
    };
    session.controlChannel = {
      readyState: 'open',
      bufferedAmount: 0,
      close() {},
      send(raw) {
        sentControl.push(JSON.parse(raw));
      },
    };

    const idrCount = () => sentControl.filter((m) => m.type === 'idr').length;

    // 1. First frame confirms startup once without spawning a second watchdog timer or rVFC probe loop
    session._watchFirstFrame();
    assert.equal(rvfcCalls, 1);
    session._testFirstCb();
    assert.equal(session._firstFrameReady, true);
    assert.equal(rvfcCalls, 1, 'no extra rVFC loop should be registered after first frame');
    assert.equal(session._watchdogTimer, undefined);
    assert.deepEqual(sentControl.map((m) => m.type), ['first_frame']);

    // 2. Anchor baseline at t=1000, then static desktop (<30 packets) -> no IDR
    await session._pollStats();
    fakeNow += 1000;
    packets += 15;
    await session._pollStats();
    assert.equal(idrCount(), 0);

    // 3. Healthy decoding (+50 packets, +30 frames) -> no IDR
    fakeNow += 1000;
    packets += 50;
    frames += 30;
    await session._pollStats();
    assert.equal(idrCount(), 0);

    // 4. Stalled decoder (+45 packets, 0 frames) -> triggers IDR once and enforces 2000ms cooldown
    fakeNow += 1000;
    packets += 45;
    await session._pollStats();
    assert.equal(idrCount(), 1);

    // Within 2000ms cooldown -> suppressed
    fakeNow += 1000;
    packets += 45;
    await session._pollStats();
    assert.equal(idrCount(), 1);

    // Past 2000ms cooldown -> triggers second IDR
    fakeNow += 1100;
    packets += 45;
    await session._pollStats();
    assert.equal(idrCount(), 2);

    // 5. Hidden/paused/unhealthy preconditions suppress stall IDR and prevent stale trigger on resume
    mockDoc.visibilityState = 'hidden';
    fakeNow += 2500;
    packets += 60;
    await session._pollStats();
    assert.equal(idrCount(), 2);

    mockDoc.visibilityState = 'visible';
    fakeNow += 1000;
    packets += 60;
    await session._pollStats(); // previous sample was ineligible -> must not trigger immediately on resume
    assert.equal(idrCount(), 2);

    session.videoEl.paused = true;
    fakeNow += 1000;
    packets += 60;
    await session._pollStats();
    assert.equal(idrCount(), 2);
  } finally {
    await session.disconnect({ notifyServer: false });
    performance.now = origPerfNow;
    if (prevDoc === undefined) delete globalThis.document;
    else globalThis.document = prevDoc;
  }
});
test('normalizeHostDisplays and WebRtcStreamSession live display list control channel', () => {
  const normalized = normalizeHostDisplays(
    [
      { index: 0, name: '\\\\.\\DISPLAY1', label: 'ROG PG27AQDM', primary: true },
      { index: 1, name: '\\\\.\\DISPLAY2', label: 'ZakoHDR', primary: false },
      { index: 2, name: '69734406', label: '69734406' },
    ],
    1
  );
  assert.equal(normalized.activeIndex, 1);
  assert.equal(normalized.displays.length, 3);
  assert.deepEqual(normalized.displays[0], {
    index: 0,
    name: '\\\\.\\DISPLAY1',
    label: 'ROG PG27AQDM',
    primary: true,
  });
  assert.deepEqual(normalized.displays[1], {
    index: 1,
    name: '\\\\.\\DISPLAY2',
    label: 'ZakoHDR',
    primary: false,
  });
  // Identical label and name collapses label to empty to avoid duplicate text in chips
  assert.equal(normalized.displays[2].label, '');

  // Missing or out-of-range activeIndex normalizes to -1 so UI does not falsely highlight #1
  assert.equal(normalizeHostDisplays([{ index: 0, name: 'D1' }], undefined).activeIndex, -1);
  assert.equal(normalizeHostDisplays([{ index: 0, name: 'D1' }], 4).activeIndex, -1);

  const sent = [];
  let receivedDisplays = null;
  const session = new WebRtcStreamSession({
    onDisplaysChanged: (msg) => {
      receivedDisplays = msg;
    },
  });
  session.controlChannel = {
    readyState: 'open',
    bufferedAmount: 0,
    send(raw) {
      sent.push(JSON.parse(raw));
    },
  };
  assert.equal(session.requestDisplays(), true);
  assert.deepEqual(sent, [{ type: 'list_displays' }]);

  session._handleControlMessage(
    JSON.stringify({
      type: 'displays',
      displays: [
        { index: 0, name: '\\\\.\\DISPLAY1', label: 'Primary', primary: true },
        { index: 1, name: '\\\\.\\DISPLAY2', label: 'ZakoHDR', primary: false },
      ],
      activeIndex: 1,
    })
  );
  assert.equal(receivedDisplays?.activeIndex, 1);
  assert.equal(receivedDisplays?.displays?.length, 2);

  // Source wiring check: useHostDisplays + useStreamSession refresh displays on drawer open / control ready and never default activeDisplayIndex to 0
  const here = path.dirname(fileURLToPath(import.meta.url));
  const displaysSrc = fs.readFileSync(
    path.resolve(here, '../../src_assets/common/play/src/use_host_displays.js'),
    'utf8'
  );
  const streamSrc = fs.readFileSync(
    path.resolve(here, '../../src_assets/common/play/src/use_stream_session.js'),
    'utf8'
  );
  const drawerSrc = fs.readFileSync(
    path.resolve(here, '../../src_assets/common/play/src/PlayQuickSettingsDrawer.vue'),
    'utf8'
  );
  assert.match(displaysSrc, /const activeDisplayIndex = ref\(-1\)/);
  assert.match(displaysSrc, /function refreshHostDisplays\(/);
  assert.match(streamSrc, /onDisplaysChanged:/);
  assert.match(drawerSrc, /emit\('refresh-host-displays'\)/);
});

test('HUD live custom resolution and portrait split adaptation/no-lift wiring', () => {
  const playAppSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayApp.vue'), 'utf8');
  const streamSrc = fs.readFileSync(path.join(PLAY_DIR, 'use_stream_session.js'), 'utf8');
  const viewportSrc = fs.readFileSync(path.join(PLAY_DIR, 'use_stage_viewport.js'), 'utf8');
  const hudBarSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayHudBar.vue'), 'utf8');
  const popoversSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayHudPopovers.vue'), 'utf8');
  const resPickerSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayResolutionPicker.vue'), 'utf8');
  const drawerSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayQuickSettingsDrawer.vue'), 'utf8');
  const customizerSrc = fs.readFileSync(path.join(PLAY_DIR, 'HudCustomizerDrawer.vue'), 'utf8');
  const customizerBodySrc = fs.readFileSync(path.join(PLAY_DIR, 'HudCustomizerBody.vue'), 'utf8');

  // 1. HUD free resolution setting button, popover, and live resize wiring
  assert.ok(hudBarSrc.includes("btnId === 'resolution'"));
  assert.ok(popoversSrc.includes("activePopover === 'resolution'"));
  assert.ok(resPickerSrc.includes('submitCustom'));
  assert.ok(resPickerSrc.includes('swapCustom'));
  assert.ok(popoversSrc.includes('<PlayResolutionPicker'));
  assert.ok(drawerSrc.includes('<PlayResolutionPicker'));
  assert.ok(hudBarSrc.includes("emit('apply-live-resolution'"));
  assert.ok(drawerSrc.includes("emit('apply-live-resolution'"));
  assert.match(customizerBodySrc, /resolution:\s*Monitor/);
  assert.ok(drawerSrc.includes('<HudCustomizerBody'));
  assert.ok(customizerSrc.includes('<HudCustomizerBody'));
  assert.ok(playAppSrc.includes('@apply-live-resolution="applyLiveResolution"'));
  assert.ok(playAppSrc.includes('@fit-window-now="fitWindowNow"'));
  assert.ok(playAppSrc.includes(':window-resolution="windowResolution"'));
  assert.match(streamSrc, /function applyLiveResolution\(/);

  // 2. Portrait split suppresses keyboard lift
  assert.match(viewportSrc, /portraitSplitActive:\s*isPortraitSplitActive\.value/);

  // 3. Portrait split adapts windowResolution to top pane instead of reusing full portrait resolution
  assert.match(viewportSrc, /portraitSplit:\s*isPortraitSplitViewport\.value/);
  assert.match(viewportSrc, /measurePortraitSplitTopInset\(/);
  assert.match(viewportSrc, /maybeResizeForCurrentWindow\(/);
});

test('PlayHudBar clamps landscape pill overflow globally and gates Mac virtual key labels by host platform', () => {
  const hudBarSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayHudBar.vue'), 'utf8');
  const customizerSrc = fs.readFileSync(path.join(PLAY_DIR, 'HudCustomizerDrawer.vue'), 'utf8');
  const customizerBodySrc = fs.readFileSync(path.join(PLAY_DIR, 'HudCustomizerBody.vue'), 'utf8');
  const drawerSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayQuickSettingsDrawer.vue'), 'utf8');
  const overlaySrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsOverlay.vue'), 'utf8');
  const paletteSrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsPaletteDrawer.vue'), 'utf8');
  const inspectorSrc = fs.readFileSync(path.join(PLAY_DIR, 'CustomButtonsInspector.vue'), 'utf8');
  const playAppSrc = fs.readFileSync(path.join(PLAY_DIR, 'PlayApp.vue'), 'utf8');

  // 1. Base HUD wrapper/stage/pill rules enforce horizontal scroll containment even above 768px (phone/tablet landscape)
  const beforeMedia768 = hudBarSrc.split('@media (max-width: 768px)')[0];
  assert.match(
    beforeMedia768,
    /\.play-hud-wrapper\s*\{[\s\S]*?width:\s*max-content;[\s\S]*?max-width:\s*calc\(100vw\s*-\s*16px/,
    'base .play-hud-wrapper must use width: max-content + viewport max-width clamp'
  );
  assert.match(
    beforeMedia768,
    /\.play-hud-stage\s*\{[\s\S]*?max-width:\s*100%;[\s\S]*?min-width:\s*0;/,
    'base .play-hud-stage must clamp to 100% width with min-width: 0'
  );
  assert.match(
    beforeMedia768,
    /\.play-hud-pill\s*\{[\s\S]*?overflow-x:\s*auto;[\s\S]*?overflow-y:\s*hidden;[\s\S]*?max-width:\s*100%;[\s\S]*?min-width:\s*0;/,
    'base .play-hud-pill must enable overflow-x: auto outside @media (max-width: 768px) so landscape buttons never spill outside the pill'
  );
  assert.match(
    beforeMedia768,
    /\.play-hud-pill\.play-hud-pill-scrollable\s*\{\s*touch-action:\s*pan-x;/,
    'overflowing HUD pill must switch touch-action to pan-x for landscape swipe scrolling'
  );
  assert.ok(beforeMedia768.includes('.play-hud-pill-fade-left'), 'scroll edge fade must apply outside @media (max-width: 768px)');
  assert.ok(hudBarSrc.includes('ResizeObserver'), 'PlayHudBar should observe pill resize to keep scroll fade & scrollable state synced');
  assert.match(
    beforeMedia768,
    /\.play-hud-btn\s*\{[\s\S]*?margin:\s*0;[\s\S]*?padding:\s*0;/,
    '.play-hud-btn must explicitly zero margin/padding so HUD renders identically without Bootstrap Reboot'
  );
  const playUiCssSrc = fs.readFileSync(path.join(PLAY_DIR, 'play_ui.css'), 'utf8');
  assert.ok(
    playUiCssSrc.includes(':where(.play-hud-wrapper, .play-shell-drawer, .cb-layer, .cb-modal)'),
    'play_ui.css must define self-contained control baseline independent of host shell CSS'
  );

  // 2. Host-platform gating for vkeys bar, toggle icons, profile pickers, palette, and inspector
  assert.ok(hudBarSrc.includes("isMacHost ? '⌘' : 'Win'"));
  assert.ok(hudBarSrc.includes('<template v-if="isMacHost">') && hudBarSrc.includes('>Ctrl</button>') && hudBarSrc.includes('>Win</button>'));
  assert.ok(hudBarSrc.includes('visibleCustomProfiles'));
  assert.ok(customizerBodySrc.includes("isMacHost ? '⌘' : 'Win'"));
  assert.ok(customizerSrc.includes(':is-mac-host="isMacHost"'));
  assert.ok(drawerSrc.includes("isMacHost ? 'Ctrl ⇄ Cmd' : 'Ctrl ⇄ Win'"));
  assert.ok(drawerSrc.includes(':is-mac-host="isMacHost"'));
  assert.ok(drawerSrc.includes('visibleCustomProfiles'));
  assert.ok(overlaySrc.includes(':profiles="visibleProfiles"'));
  assert.ok(overlaySrc.includes(':host-platform="hostPlatform"'));
  assert.ok(paletteSrc.includes('getWidgetPaletteGroupsForPlatform(props.hostPlatform)'));
  assert.ok(inspectorSrc.includes('getModifierOptionsForPlatform(props.hostPlatform)'));
  assert.ok(inspectorSrc.includes('getKeyGroupsForPlatform(props.hostPlatform)'));
  assert.ok(inspectorSrc.includes('getSymbolQuickPicksForPlatform(props.hostPlatform)'));
  assert.ok(playAppSrc.includes(':is-mac-host="isMacHost"'));
  assert.ok(playAppSrc.includes('isBuiltinProfileMismatchedForHost('));
});

test('3-tier jitterMode updates video receiver only, syncs deferred mode on DataChannel open, and notifies host', () => {
  const sent = [];
  const videoReceiver = { track: { kind: 'video' }, jitterBufferTarget: 0 };
  const audioReceiver = { track: { kind: 'audio' }, jitterBufferTarget: 15 };
  const sess = new WebRtcStreamSession({});
  sess.pc = { getReceivers: () => [videoReceiver, audioReceiver] };
  sess.controlChannel = {
    readyState: 'connecting',
    bufferedAmount: 0,
    send(raw) {
      sent.push(JSON.parse(raw));
    },
  };

  // Pre-open switch updates video receiver immediately, leaves audio receiver untouched, and defers host sync
  sess.setStatsPollingMode({ jitterMode: 'smooth' });
  assert.equal(videoReceiver.jitterBufferTarget, null);
  assert.equal(audioReceiver.jitterBufferTarget, 15, 'audio receiver must never be overwritten by video jitterMode');
  assert.equal(sent.length, 0);

  // When control DataChannel opens, deferred jitterMode syncs automatically
  sess.controlChannel.readyState = 'open';
  sess._syncHostJitterMode();
  assert.deepEqual(sent.at(-1), { type: 'set_jitter_mode', mode: 'smooth' });

  // Duplicate open sync is a no-op
  sess._syncHostJitterMode();
  assert.equal(sent.length, 1);

  sess.setStatsPollingMode({ jitterMode: 'balanced' });
  assert.equal(videoReceiver.jitterBufferTarget, 20);
  assert.equal(audioReceiver.jitterBufferTarget, 15);
  assert.deepEqual(sent.at(-1), { type: 'set_jitter_mode', mode: 'balanced' });

  sess.setStatsPollingMode({ jitterMode: 'ultra' });
  assert.equal(videoReceiver.jitterBufferTarget, 0);
  assert.equal(audioReceiver.jitterBufferTarget, 15);
  assert.deepEqual(sent.at(-1), { type: 'set_jitter_mode', mode: 'ultra' });

  const offerPayload = buildOfferPayload({ jitterMode: 'smooth' }, 'v=0\r\n', { clientId: 'test-client-3tier' });
  assert.equal(offerPayload.jitterMode, 'smooth');
});

test('Shared computeVideoContentRect drives cover/fill render dimensions in WebRtcStreamSession and avoids getComputedStyle in StreamInputHandler', async () => {
  // 1. Pure shared helper across contain / cover / fill
  const cContain = computeVideoContentRect(2000, 800, 1920, 1080, 'contain');
  assert.ok(Math.abs(cContain.width - (800 * 16) / 9) < 0.5);
  assert.ok(cContain.offsetX > 280);
  const cCover = computeVideoContentRect(2000, 800, 1920, 1080, 'cover');
  assert.equal(cCover.width, 2000);
  assert.ok(Math.abs(cCover.height - (2000 * 9) / 16) < 0.5);
  assert.ok(cCover.offsetY < 0);
  assert.deepEqual(computeVideoContentRect(2000, 800, 1920, 1080, 'fill'), {
    offsetX: 0,
    offsetY: 0,
    width: 2000,
    height: 800,
  });

  // 2. WebRtcStreamSession._pollStats respects cover/fill via getVideoFitMode
  let reportedStats = null;
  let currentFit = 'cover';
  const sess = new WebRtcStreamSession({
    onStats: (s) => {
      reportedStats = s;
    },
    getVideoFitMode: () => currentFit,
  });
  sess.videoEl = {
    videoWidth: 1920,
    videoHeight: 1080,
    getBoundingClientRect: () => ({ width: 2000, height: 800 }),
  };
  sess._cachedVideoRect = { width: 2000, height: 800 };
  sess.pc = { getStats: async () => new Map() };
  await sess._pollStats();
  assert.equal(reportedStats.renderWidth, 2000);
  assert.equal(reportedStats.renderHeight, 1125);

  currentFit = 'fill';
  await sess._pollStats();
  assert.equal(reportedStats.renderWidth, 2000);
  assert.equal(reportedStats.renderHeight, 800);

  // 3. StreamInputHandler uses injected fitMode and never calls window.getComputedStyle
  const prevWin = globalThis.window;
  let computedStyleCalls = 0;
  globalThis.window = {
    getComputedStyle() {
      computedStyleCalls += 1;
      return { objectFit: 'contain' };
    },
  };
  try {
    const sent = [];
    const handler = new StreamInputHandler({
      targetEl: {},
      videoEl: {
        videoWidth: 1920,
        videoHeight: 1080,
        style: {},
        getBoundingClientRect: () => ({ left: 0, top: 0, width: 2000, height: 800 }),
      },
      session: { sendMotionBinary: (b) => sent.push(b), sendControlBinary: () => {} },
      options: { fitMode: 'fill' },
    });
    const pt = handler._clientToNormalized(1000, 400);
    assert.deepEqual(pt, { normX: 0.5, normY: 0.5 });
    handler.updateOptions({ fitMode: 'cover' });
    const ptCover = handler._clientToNormalized(1000, 400);
    assert.deepEqual(ptCover, { normX: 0.5, normY: 0.5 });
    assert.equal(computedStyleCalls, 0, 'StreamInputHandler must never call window.getComputedStyle on pointer moves');
  } finally {
    if (prevWin === undefined) delete globalThis.window;
    else globalThis.window = prevWin;
  }
});

test('classifyFreezeDelta and WebRtcStreamSession filter idle freezes client-side without server signaling', async () => {
  // 1. Pure classifier checks
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 5, firstFrameReady: true }),
    { realDelta: 0, idleDelta: 5 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: true, nackDelta: 2, jitterBufferDeltaMs: 1 }),
    { realDelta: 0, idleDelta: 2 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: true, nackDelta: 2, jitterBufferDeltaMs: 18 }),
    { realDelta: 2, idleDelta: 0 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: true, packetsLostDelta: 1 }),
    { realDelta: 2, idleDelta: 0 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: true, jitterBufferMs: 50 }),
    { realDelta: 2, idleDelta: 0 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: true, inactivePlayback: true, packetsLostDelta: 1 }),
    { realDelta: 0, idleDelta: 2 }
  );
  assert.deepEqual(
    classifyFreezeDelta({ deltaRawFreezes: 2, firstFrameReady: false, packetsLostDelta: 5 }),
    { realDelta: 0, idleDelta: 0 }
  );

  // 2. End-to-end WebRtcStreamSession._pollStats
  let reported = null;
  const sess = new WebRtcStreamSession({
    onStats: (s) => {
      reported = s;
    },
  });
  sess._firstFrameReady = true;
  sess.videoEl = {
    paused: false,
    videoWidth: 2560,
    videoHeight: 1236,
    getBoundingClientRect: () => ({ width: 1280, height: 618 }),
  };
  sess._cachedVideoRect = { width: 1280, height: 618 };

  let inbound = {
    type: 'inbound-rtp',
    kind: 'video',
    timestamp: 1000,
    framesDecoded: 100,
    totalDecodeTime: 0.04,
    jitterBufferDelay: 0.02,
    jitterBufferEmittedCount: 100,
    packetsReceived: 1000,
    packetsLost: 0,
    bytesReceived: 500_000,
    framesDropped: 0,
    nackCount: 0,
    pliCount: 0,
    freezeCount: 0,
    framesPerSecond: 60,
  };
  sess.pc = {
    getStats: async () => new Map([['v', { ...inbound }]]),
  };

  // Baseline poll
  await sess._pollStats();
  assert.equal(reported.freezeCount, 0);
  assert.equal(reported.idleFreezeCount, 0);

  // Idle / micro-idle pacing with clean transport (even with 1 recovered NACK & low JB) -> idleFreezeCount only
  inbound = {
    ...inbound,
    timestamp: 2000,
    framesDecoded: 148,
    totalDecodeTime: 0.06,
    jitterBufferDelay: 0.04,
    jitterBufferEmittedCount: 148,
    packetsReceived: 1080,
    bytesReceived: 530_000,
    nackCount: 1,
    freezeCount: 5,
    framesPerSecond: 48,
  };
  await sess._pollStats();
  assert.equal(reported.freezeCount, 0);
  assert.equal(reported.idleFreezeCount, 5);

  // Real RTX stall (NACK + JB spike >= 15ms) -> counted as real freeze
  inbound = {
    ...inbound,
    timestamp: 3000,
    framesDecoded: 208,
    totalDecodeTime: 0.084,
    jitterBufferDelay: 1.24,
    jitterBufferEmittedCount: 208,
    packetsReceived: 1500,
    bytesReceived: 900_000,
    nackCount: 12,
    freezeCount: 7,
    framesPerSecond: 60,
  };
  await sess._pollStats();
  assert.equal(reported.freezeCount, 2);
  assert.equal(reported.idleFreezeCount, 5);

  // Real packet loss -> counted as real freeze
  inbound = {
    ...inbound,
    timestamp: 4000,
    framesDecoded: 258,
    totalDecodeTime: 0.104,
    jitterBufferDelay: 1.26,
    jitterBufferEmittedCount: 258,
    packetsReceived: 1800,
    packetsLost: 4,
    bytesReceived: 1_200_000,
    freezeCount: 8,
    framesPerSecond: 50,
  };
  await sess._pollStats();
  assert.equal(reported.freezeCount, 3);
  assert.equal(reported.idleFreezeCount, 5);
});

test('play/ stays decoupled from admin/ and keeps minimal-capability host downgrade clean', () => {
  const playDir = fileURLToPath(new URL('../../src_assets/common/play/src', import.meta.url));
  const entries = fs.readdirSync(playDir).filter((name) => /\.(js|ts|vue)$/.test(name));
  assert.ok(entries.length >= 38, `expected full play/ module set, got ${entries.length}`);

  for (const name of entries) {
    const src = fs.readFileSync(path.join(playDir, name), 'utf8');
    assert.equal(
      /from\s+['"]\.\.\/admin\b|import\s*\(\s*['"]\.\.\/admin\b/.test(src),
      false,
      `play/${name} must not reverse-import admin/`
    );
  }

  const overlaySrc = fs.readFileSync(path.join(playDir, 'CustomButtonsOverlay.vue'), 'utf8');
  assert.equal(
    /\bclearInspectorSession\b/.test(overlaySrc),
    false,
    'CustomButtonsOverlay.vue must not call removed clearInspectorSession()'
  );

  const minimalCaps = normalizeServerCapabilities({ capabilities: {} });
  assert.deepEqual(
    {
      hidpiScale: minimalCaps.hidpiScale,
      localCursor: minimalCaps.localCursor,
      adaptiveResolution: minimalCaps.adaptiveResolution,
      virtualDisplay: minimalCaps.virtualDisplay,
      mic: minimalCaps.mic,
      clipboard: minimalCaps.clipboard,
      fileTransfer: minimalCaps.fileTransfer,
      canConfigureUploadDir: minimalCaps.canConfigureUploadDir,
      displayP3: minimalCaps.displayP3,
      hdr: minimalCaps.hdr,
    },
    {
      hidpiScale: false,
      localCursor: false,
      adaptiveResolution: false,
      virtualDisplay: false,
      mic: false,
      clipboard: false,
      fileTransfer: false,
      canConfigureUploadDir: false,
      displayP3: false,
      hdr: false,
    }
  );
});
