/**
 * Generic WebRTC streaming session manager for Mizar (/play).
 *
 * Wire contract:
 *   GET  /api/webrtc/config -> { apps, codecs, micEnabled, clipboardEnabled, defaultPacketsize, iceServers, hasTurnRelay }
 *   POST /api/webrtc/offer  -> { sessionId, sdp, type: "answer", negotiated }
 *   POST /api/webrtc/stop   -> { sessionId }
 */

import { getCsrfHeaders, postJson, setCsrfHeadersProvider } from './play_http.js';
import { computeVideoContentRect } from './webgl_renderer.js';

export { getCsrfHeaders, setCsrfHeadersProvider };

const ICE_GATHER_TIMEOUT_MS = 800;
const ICE_GATHER_TIMEOUT_EXTERNAL_MS = 2500;
const ICE_GATHER_HOST_SETTLE_MS = 60;
const ICE_GATHER_MDNS_SETTLE_MS = 100;
const ICE_GATHER_SRFLX_SETTLE_MS = 150;
const ICE_GATHER_SRFLX_WITH_TURN_SETTLE_MS = 350;
const ICE_GATHER_RELAY_SETTLE_MS = 150;
const STATS_INTERVAL_ACTIVE_MS = 1000;
const STATS_INTERVAL_IDLE_MS = 5000;
const STATS_TELEMETRY_IDLE_MS = 5000;
const STATS_TELEMETRY_JITTER_TOLERANCE_MS = 250;
const BALANCED_JITTER_TARGET_MS = 20;
const STALL_MIN_PACKETS = 30;
const STALL_IDR_COOLDOWN_MS = 2000;
const PLAYBACK_INACTIVE_GRACE_MS = 500;
const FREEZE_IMPAIRMENT_JB_MS = 45;
const FREEZE_IMPAIRMENT_JB_SPIKE_MS = 15;
const FREEZE_IMPAIRMENT_DECODE_MS = 30;

export function classifyFreezeDelta({
  deltaRawFreezes = 0,
  firstFrameReady = true,
  inactivePlayback = false,
  packetsLostDelta = 0,
  framesDroppedDelta = 0,
  pliDelta = 0,
  nackDelta = 0,
  jitterBufferMs = 0,
  jitterBufferDeltaMs = 0,
  decodeMs = 0,
  decoderStalled = false,
} = {}) {
  const delta = Math.max(0, Number(deltaRawFreezes) || 0);
  if (delta === 0 || !firstFrameReady) {
    return { realDelta: 0, idleDelta: 0 };
  }
  const transportOrDecodeImpaired =
    packetsLostDelta > 0 ||
    framesDroppedDelta > 0 ||
    pliDelta > 0 ||
    jitterBufferMs >= FREEZE_IMPAIRMENT_JB_MS ||
    (nackDelta > 0 && jitterBufferDeltaMs >= FREEZE_IMPAIRMENT_JB_SPIKE_MS) ||
    decodeMs >= FREEZE_IMPAIRMENT_DECODE_MS ||
    decoderStalled;
  if (inactivePlayback || !transportOrDecodeImpaired) {
    return { realDelta: 0, idleDelta: delta };
  }
  return { realDelta: delta, idleDelta: 0 };
}

export function resolveStatsPollingIntervalMs({ uiVisible = true, abrActive = false } = {}) {
  return uiVisible || abrActive ? STATS_INTERVAL_ACTIVE_MS : STATS_INTERVAL_IDLE_MS;
}
const MOTION_BUFFER_HIGH_WATER = 65536;
const CONTROL_BUFFER_HIGH_WATER = 1024 * 1024;
const DEFAULT_MAX_SCTP_MESSAGE_SIZE = 256 * 1024;
export const CLIPBOARD_INLINE_THRESHOLD_BYTES = 60_000;
export const CLIPBOARD_MAX_BLOB_BYTES = 64 * 1024 * 1024;
export const CLIPBOARD_FILE_OFFER_MIME = 'application/vnd.sunshine.file-offer+json';
const CLIPBOARD_OFFER_ID_RE = /^[0-9a-f]{64}$/;
const CLIPBOARD_BLOB_ID_RE = /^[A-Za-z0-9_-]{1,128}$/;

export function normalizeJitterMode(mode) {
  if (mode === 'balanced' || mode === 'smooth') return mode;
  return 'ultra';
}

export function jitterTargetForMode(mode) {
  const normalized = normalizeJitterMode(mode);
  if (normalized === 'smooth') return 'auto';
  if (normalized === 'balanced') return BALANCED_JITTER_TARGET_MS;
  return 0;
}

export function parseClipboardFileOffer(raw) {
  if (!raw || typeof raw !== 'object') return null;
  const id = typeof raw.id === 'string' ? raw.id : '';
  if (!CLIPBOARD_OFFER_ID_RE.test(id)) return null;

  let entries = [];
  let legacy = false;
  if (Array.isArray(raw.files)) {
    entries = raw.files
      .map((entry, idx) => {
        if (!entry || typeof entry !== 'object' || typeof entry.path !== 'string' || !entry.path) {
          return null;
        }
        return {
          index: idx,
          path: entry.path,
          name: entry.path.split('/').pop() || entry.path,
          size: Number.isFinite(Number(entry.size)) && Number(entry.size) >= 0 ? Number(entry.size) : 0,
          dir: Boolean(entry.dir),
        };
      })
      .filter(Boolean);
  } else if (typeof raw.name === 'string' && raw.name && !raw.name.includes('/')) {
    legacy = true;
    entries = [
      {
        index: 0,
        path: raw.name,
        name: raw.name,
        size: Number.isFinite(Number(raw.size)) && Number(raw.size) >= 0 ? Number(raw.size) : 0,
        dir: false,
      },
    ];
  }

  const downloadableFiles = entries.filter((e) => !e.dir);
  if (downloadableFiles.length === 0) return null;

  const computedTotal = downloadableFiles.reduce((acc, e) => acc + e.size, 0);
  const totalSize =
    Number.isFinite(Number(raw.total_size)) && Number(raw.total_size) >= 0
      ? Number(raw.total_size)
      : computedTotal;
  const expiresIn =
    Number.isFinite(Number(raw.expires_in)) && Number(raw.expires_in) > 0
      ? Math.min(3600, Math.round(Number(raw.expires_in)))
      : 3600;

  return {
    id,
    legacy,
    entries,
    downloadableFiles,
    totalSize,
    expiresIn,
  };
}

export function buildClipboardFileDownloadUrl(offerId, index, legacy = false) {
  const safeId = encodeURIComponent(String(offerId || ''));
  if (legacy) {
    return `/api/webrtc/clipboard/file-transfer/${safeId}`;
  }
  return `/api/webrtc/clipboard/file-transfer/${safeId}/${encodeURIComponent(String(index))}`;
}
export const CLIENT_ID_STORAGE_KEY = 'mizar.play.clientId.v1';
const CLIENT_ID_RE = /^[A-Za-z0-9_-]{8,64}$/;
let memoryFallbackClientId = '';

function generateClientUuid() {
  if (typeof globalThis.crypto?.randomUUID === 'function') {
    return globalThis.crypto.randomUUID();
  }
  const bytes = new Uint8Array(16);
  if (typeof globalThis.crypto?.getRandomValues === 'function') {
    globalThis.crypto.getRandomValues(bytes);
  } else {
    for (let i = 0; i < bytes.length; i += 1) {
      bytes[i] = Math.floor(Math.random() * 256);
    }
  }
  bytes[6] = (bytes[6] & 0x0f) | 0x40;
  bytes[8] = (bytes[8] & 0x3f) | 0x80;
  const hex = Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
  return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
}

export function getOrCreateClientId(storage) {
  let targetStorage = storage;
  if (targetStorage === undefined && typeof globalThis.localStorage !== 'undefined') {
    targetStorage = globalThis.localStorage;
  }
  if (targetStorage && typeof targetStorage.getItem === 'function') {
    try {
      const existing = String(targetStorage.getItem(CLIENT_ID_STORAGE_KEY) || '').trim();
      if (CLIENT_ID_RE.test(existing)) {
        return existing;
      }
      const created = generateClientUuid();
      if (typeof targetStorage.setItem === 'function') {
        targetStorage.setItem(CLIENT_ID_STORAGE_KEY, created);
      }
      return created;
    } catch (_) {
      // Fall through to in-memory session clientId when storage is blocked
    }
  }
  if (!CLIENT_ID_RE.test(memoryFallbackClientId)) {
    memoryFallbackClientId = generateClientUuid();
  }
  return memoryFallbackClientId;
}

export function normalizeCustomScreenMode(value) {
  const num = Number(value);
  if (Number.isInteger(num) && num >= 0 && num <= 4) {
    return num;
  }
  return -1;
}

export function normalizeServerCapabilities(cfg = {}) {
  const platform = typeof cfg?.platform === 'string' ? cfg.platform.trim().toLowerCase() : '';
  const isWin = platform === 'windows' || platform === 'win32';
  const isMac = platform === 'macos' || platform === 'darwin' || platform === '';
  const caps = cfg && typeof cfg.capabilities === 'object' && cfg.capabilities !== null ? cfg.capabilities : null;
  const hasExplicitCaps = caps !== null;
  // Modern hosts that provide a `capabilities` object declare optional features explicitly:
  // omitted capabilities default to false rather than guessing by platform or enabling fileTransfer.
  // Legacy hosts without `capabilities` keep their previous platform/top-level flag fallbacks.
  const pick = (key, legacyFallback, explicitFallback = false) => {
    if (hasExplicitCaps) {
      return typeof caps[key] === 'boolean' ? caps[key] : explicitFallback;
    }
    return legacyFallback;
  };
  const pickPositiveInt = (key, fallback, minVal, maxVal) => {
    const val = hasExplicitCaps ? caps[key] : undefined;
    if (typeof val === 'boolean' || val === null || val === '') {
      return fallback;
    }
    const raw = Number(val);
    if (Number.isFinite(raw) && raw > 0) {
      return Math.min(maxVal, Math.max(minVal, Math.round(raw)));
    }
    return fallback;
  };
  const pickCodecMap = (key) => {
    const raw = caps && typeof caps[key] === 'object' && caps[key] !== null ? caps[key] : null;
    return {
      h264: Boolean(raw?.h264),
      hevc: Boolean(raw?.hevc),
      av1: Boolean(raw?.av1),
    };
  };
  const legacyFileTransfer = typeof cfg?.fileTransferEnabled === 'boolean' ? cfg.fileTransferEnabled : true;
  const minBitrateKbps = pickPositiveInt('minBitrateKbps', 1000, 500, 500000);
  const maxBitrateKbps = pickPositiveInt('maxBitrateKbps', 500000, minBitrateKbps, 500000);
  return {
    hidpiScale: pick('hidpiScale', isMac || isWin),
    localCursor: pick('localCursor', isMac && !isWin),
    adaptiveResolution: pick('adaptiveResolution', isMac && !isWin),
    virtualDisplay: pick('virtualDisplay', isWin),
    mic: pick('mic', Boolean(cfg?.micEnabled)),
    clipboard: pick('clipboard', Boolean(cfg?.clipboardEnabled)),
    fileTransfer: pick('fileTransfer', legacyFileTransfer),
    canConfigureUploadDir: pick('canConfigureUploadDir', false),
    displayP3: pick('displayP3', isMac && !isWin),
    hdr: pick('hdr', false),
    tenBit: pickCodecMap('tenBit'),
    yuv444: pickCodecMap('yuv444'),
    tenBitYuv444: pickCodecMap('tenBitYuv444'),
    maxFps: pickPositiveInt('maxFps', 500, 15, 500),
    minBitrateKbps,
    maxBitrateKbps,
  };
}

/**
 * @param {Record<string, any>} [options]
 * @param {string} [sdp]
 * @param {{ micActive?: boolean, effectiveForceRelay?: boolean, clientId?: string }} [meta]
 */
export function buildOfferPayload(
  options = {},
  sdp = '',
  { micActive = false, effectiveForceRelay = false, clientId = undefined } = {}
) {
  const resolvedClientId = CLIENT_ID_RE.test(String(clientId || '').trim())
    ? String(clientId).trim()
    : getOrCreateClientId();
  return {
    sdp,
    type: 'offer',
    clientId: resolvedClientId,
    width: options.width,
    height: options.height,
    fps: options.fps,
    bitrateKbps: options.bitrateKbps,
    scale: options.scale,
    codec: options.codec,
    appid: options.appid,
    useVdd: Boolean(options.useVdd),
    customScreenMode: normalizeCustomScreenMode(options.customScreenMode),
    enableMic: Boolean(micActive),
    enableClipboard: Boolean(options.enableClipboard),
    hostAudio: Boolean(options.hostAudio),
    audioBitrateKbps: Number(options.audioBitrateKbps) || 64,
    audioPacketDurationMs: Number(options.audioPacketDurationMs) || 20,
    audioVbr: options.audioVbr !== false,
    audioSilenceSuppression: options.audioSilenceSuppression !== false,
    fullRange: Boolean(options.fullRange),
    bitDepth: Number(options.bitDepth) === 10 ? 10 : 8,
    chromaSubsampling: options.chromaSubsampling === '444' ? '444' : '420',
    colorSpace: ['p3', 'bt2020'].includes(options.colorSpace) ? options.colorSpace : 'bt709',
    hdrMode: ['pq', 'hlg'].includes(options.hdrMode) ? options.hdrMode : 'sdr',
    jitterMode: normalizeJitterMode(options.jitterMode),
    enableAbr: Boolean(options.enableAbr),
    enableAdaptiveResolution: Boolean(options.enableAdaptiveResolution),
    forceRelay: Boolean(effectiveForceRelay),
    packetsize: Number(options.packetsize) || 0,
  };
}

const utf8Encoder = typeof TextEncoder !== 'undefined' ? new TextEncoder() : null;

function utf8ByteLength(str) {
  if (utf8Encoder) return utf8Encoder.encode(str).byteLength;
  return str.length * 2;
}

function round1(v) {
  return Math.round((Number(v) || 0) * 10) / 10;
}

export function preferVideoCodec(transceiver, requestedCodec) {
  if (
    !transceiver ||
    typeof RTCRtpReceiver === 'undefined' ||
    typeof RTCRtpReceiver.getCapabilities !== 'function' ||
    typeof transceiver.setCodecPreferences !== 'function'
  ) {
    return;
  }

  const caps = RTCRtpReceiver.getCapabilities('video');
  if (!caps || !Array.isArray(caps.codecs) || caps.codecs.length === 0) return;

  const rawCodec = typeof requestedCodec === 'string' ? requestedCodec.trim().toLowerCase() : '';
  const codecKey = rawCodec || 'auto';

  const av1Codecs = [];
  const hevcCodecs = [];
  const h264Codecs = [];
  const rtx = [];
  const rest = [];

  for (const codec of caps.codecs) {
    const mime = (codec?.mimeType || '').toLowerCase();
    if (mime === 'video/av1') {
      av1Codecs.push(codec);
    } else if (mime === 'video/h265' || mime === 'video/hevc') {
      hevcCodecs.push(codec);
    } else if (mime === 'video/h264') {
      h264Codecs.push(codec);
    } else if (mime === 'video/rtx') {
      rtx.push(codec);
    } else {
      rest.push(codec);
    }
  }

  const codecOrderMap = {
    av1: [av1Codecs, hevcCodecs, h264Codecs],
    hevc: [hevcCodecs, h264Codecs, av1Codecs],
    h264: [h264Codecs, hevcCodecs, av1Codecs],
    auto: [hevcCodecs, av1Codecs, h264Codecs],
  };
  const preferred = (codecOrderMap[codecKey] || codecOrderMap.auto).flat();

  if (preferred.length === 0) return;

  try {
    transceiver.setCodecPreferences([...preferred, ...rtx, ...rest]);
  } catch (err) {
    console.warn('[play] Failed to set video codec preferences:', err);
  }
}

function classifyIceCandidate(candidate) {
  if (!candidate) return '';
  const line = typeof candidate.candidate === 'string' ? candidate.candidate : '';
  const typeMatch = /\btyp\s+(host|srflx|prflx|relay)\b/i.exec(line);
  const rawType = (typeMatch ? typeMatch[1] : candidate.type || '').toLowerCase();
  if (rawType === 'relay') return 'relay';
  if (rawType === 'srflx') return 'srflx';
  if (rawType === 'host') {
    if (/\S+\.local\b/i.test(line)) {
      return 'host-mdns';
    }
    return 'host-ip';
  }
  return rawType;
}

export function waitForIceGathering(pc, timeoutMs = ICE_GATHER_TIMEOUT_MS, options = {}) {
  if (pc.iceGatheringState === 'complete') {
    return Promise.resolve();
  }
  const { hasExternalIce = false, hasTurn = false, forceRelay = false } = options;
  return new Promise((resolve) => {
    let settled = false;
    let settleTimer = null;
    let settleDeadlineMs = Infinity;

    const finish = () => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      if (settleTimer !== null) {
        clearTimeout(settleTimer);
        settleTimer = null;
      }
      pc.removeEventListener('icegatheringstatechange', onStateChange);
      pc.removeEventListener('icecandidate', onIceCandidate);
      resolve();
    };

    const scheduleEarlySettle = (delayMs) => {
      const targetDeadline = Date.now() + delayMs;
      if (targetDeadline >= settleDeadlineMs) {
        return;
      }
      settleDeadlineMs = targetDeadline;
      if (settleTimer !== null) {
        clearTimeout(settleTimer);
      }
      settleTimer = setTimeout(finish, delayMs);
    };

    const onStateChange = () => {
      if (pc.iceGatheringState === 'complete') {
        finish();
      }
    };

    const onIceCandidate = (event) => {
      if (!event?.candidate || !event.candidate.candidate) {
        finish();
        return;
      }
      const kind = classifyIceCandidate(event.candidate);
      if (forceRelay) {
        if (kind === 'relay') {
          scheduleEarlySettle(ICE_GATHER_RELAY_SETTLE_MS);
        }
        return;
      }
      if (!hasExternalIce) {
        if (kind === 'host-ip') {
          scheduleEarlySettle(ICE_GATHER_HOST_SETTLE_MS);
        } else if (kind === 'host-mdns') {
          scheduleEarlySettle(ICE_GATHER_MDNS_SETTLE_MS);
        }
        return;
      }
      if (kind === 'relay') {
        scheduleEarlySettle(ICE_GATHER_RELAY_SETTLE_MS);
      } else if (kind === 'srflx') {
        scheduleEarlySettle(hasTurn ? ICE_GATHER_SRFLX_WITH_TURN_SETTLE_MS : ICE_GATHER_SRFLX_SETTLE_MS);
      }
    };

    const timer = setTimeout(finish, timeoutMs);
    pc.addEventListener('icegatheringstatechange', onStateChange);
    pc.addEventListener('icecandidate', onIceCandidate);
  });
}

export function normalizeHostDisplays(rawDisplays, activeIndexRaw = -1) {
  const displays = [];
  if (Array.isArray(rawDisplays)) {
    for (let i = 0; i < rawDisplays.length; i += 1) {
      const item = rawDisplays[i];
      if (!item || typeof item !== 'object') continue;
      const idx = Number.isInteger(item.index) && item.index >= 0 ? item.index : i;
      const name = typeof item.name === 'string' ? item.name.trim() : '';
      const rawLabel = typeof item.label === 'string' ? item.label.trim() : '';
      const label = rawLabel && rawLabel !== name ? rawLabel : '';
      displays.push({
        index: idx,
        name,
        label,
        primary: Boolean(item.primary),
      });
    }
  }
  const parsedActive =
    typeof activeIndexRaw === 'number' && Number.isInteger(activeIndexRaw) && activeIndexRaw >= 0
      ? activeIndexRaw
      : -1;
  const activeIndex =
    parsedActive >= 0 && (displays.length === 0 || displays.some((d) => d.index === parsedActive))
      ? parsedActive
      : -1;
  return { displays, activeIndex };
}

const CONFIG_TIMEOUT_MS = 10000;
const OFFER_TIMEOUT_MS = 30000;
const STOP_TIMEOUT_MS = 5000;

function createRequestTimeoutSignal(timeoutMs, externalSignal = null) {
  const controller = new AbortController();
  const onExternalAbort = () => controller.abort(externalSignal.reason);
  if (externalSignal) {
    if (externalSignal.aborted) {
      onExternalAbort();
      return { signal: controller.signal, cleanup() {} };
    }
    externalSignal.addEventListener('abort', onExternalAbort, { once: true });
  }
  const timer = setTimeout(() => {
    const err = new Error(`Request timed out after ${timeoutMs}ms`);
    err.name = 'TimeoutError';
    controller.abort(err);
  }, timeoutMs);
  return {
    signal: controller.signal,
    cleanup() {
      clearTimeout(timer);
      externalSignal?.removeEventListener('abort', onExternalAbort);
    },
  };
}

export async function fetchWebRtcConfig(signal) {
  const req = createRequestTimeoutSignal(CONFIG_TIMEOUT_MS, signal);
  try {
    const res = await fetch('/api/webrtc/config', {
      signal: req.signal,
      method: 'GET',
      credentials: 'same-origin',
      headers: { Accept: 'application/json' },
    });
    if (!res.ok) {
      throw new Error(`Config request failed (${res.status})`);
    }
    return res.json();
  } finally {
    req.cleanup();
  }
}

export async function disconnectAllHostSessions() {
  const headers = { Accept: 'application/json' };
  const req = createRequestTimeoutSignal(CONFIG_TIMEOUT_MS);
  try {
    let res = await postJson('/api/webrtc/disconnect-all', {}, { headers, signal: req.signal });
    if (res.status === 404) {
      res = await postJson('/api/apps/close', {}, { headers, signal: req.signal });
    }
    if (!res.ok) {
      throw new Error(`Disconnect all failed (${res.status})`);
    }
    return res.json().catch(() => ({ status: true }));
  } finally {
    req.cleanup();
  }
}

export class WebRtcStreamSession {
  constructor(callbacks = {}) {
    this.callbacks = callbacks;
    this.lifetime = new AbortController();
    this.pc = null;
    this.controlChannel = null;
    this.motionChannel = null;
    this.remoteStream = null;
    this.remoteAudioTrack = null;
    this.audioMuted = false;
    this.micStream = null;
    this.videoEl = null;
    this.sessionId = null;
    this.negotiated = null;
    this.clipboardBlobSupported = false;
    this.clipboardAck = false;
    this._clipboardSequence = 0;
    this._clipboardPending = new Map();
    this.statsTimer = null;
    this.statsInFlight = false;
    this.statsIntervalMs = STATS_INTERVAL_ACTIVE_MS;
    this.statsUiVisible = true;
    this.statsAbrActive = false;
    this.jitterMode = 'ultra';
    this._lastSyncedHostJitterMode = 'ultra';
    this._sentInitialStats = false;
    this._lastTelemetrySentMs = 0;
    this._videoResizeObserver = null;
    this._cachedVideoRect = { width: 0, height: 0 };
    this.prevVideoStats = null;
    this.lastAppliedJitterTargetMs = null;
    this.closed = false;
    this._fatalReported = false;
    this._videoPlaybackHandler = null;
    this._firstFrameReady = false;
    this._cancelFirstFrame = null;
    this._lastStallIdrMs = null;
    this._lastInactivePlaybackAtMs = null;
    this._realFreezeCount = 0;
    this._idleFreezeCount = 0;
  }

  _detachVideoPlaybackListeners() {
    if (this._videoResizeObserver) {
      try {
        this._videoResizeObserver.disconnect();
      } catch (_) {}
      this._videoResizeObserver = null;
    }
    this._cachedVideoRect = { width: 0, height: 0 };
    if (this.videoEl && this._videoPlaybackHandler && typeof this.videoEl.removeEventListener === 'function') {
      try {
        this.videoEl.removeEventListener('loadedmetadata', this._videoPlaybackHandler);
        this.videoEl.removeEventListener('canplay', this._videoPlaybackHandler);
      } catch (_) {}
    }
    this._videoPlaybackHandler = null;
  }

  _attachVideoResizeObserver(videoEl) {
    if (!videoEl) return;
    const syncRect = () => {
      if (this.closed || this.videoEl !== videoEl) return;
      if (typeof videoEl.getBoundingClientRect === 'function') {
        const r = videoEl.getBoundingClientRect();
        this._cachedVideoRect = { width: r.width || 0, height: r.height || 0 };
      }
    };
    syncRect();
    if (typeof ResizeObserver === 'function') {
      try {
        this._videoResizeObserver = new ResizeObserver(() => {
          syncRect();
        });
        this._videoResizeObserver.observe(videoEl);
      } catch (_) {
        this._videoResizeObserver = null;
      }
    }
  }

  async ensureVideoPlayback() {
    const videoEl = this.videoEl;
    if (!videoEl || this.closed || !videoEl.srcObject || typeof videoEl.play !== 'function') {
      return false;
    }
    try {
      const maybePromise = videoEl.play();
      if (maybePromise && typeof maybePromise.then === 'function') {
        await maybePromise;
      }
      return true;
    } catch (err) {
      if (this.closed || this.videoEl !== videoEl) return false;
      const errName = err?.name || '';
      if (!videoEl.muted && errName === 'NotAllowedError') {
        try {
          this.setAudioMuted(true);
          const retry = videoEl.play();
          if (retry && typeof retry.then === 'function') {
            await retry;
          }
          this.callbacks.onAutoplayMuted?.();
          return true;
        } catch (mutedErr) {
          console.warn('[play] Muted video autoplay fallback failed:', mutedErr);
        }
      } else {
        console.warn('[play] Video autoplay play() notice:', err);
      }
      return false;
    }
  }

  async _notifyServerStop(sessionId, { beacon = false } = {}) {
    if (!sessionId) return;
    if (beacon) {
      try {
        // navigator.sendBeacon cannot attach CSRF headers (e.g. Foundation Sunshine X-CSRF-Token);
        // fetch(..., { keepalive: true }) preserves page-unload delivery with CSRF headers intact.
        postJson('/api/webrtc/stop', { sessionId }, { keepalive: true }).catch(() => {});
      } catch (_) {}
      return;
    }
    const req = createRequestTimeoutSignal(STOP_TIMEOUT_MS);
    try {
      await postJson('/api/webrtc/stop', { sessionId }, { signal: req.signal });
    } catch (_) {
      // Best-effort teardown notification
    } finally {
      req.cleanup();
    }
  }

  _reportFatalDisconnect(reason, pc = this.pc) {
    if (this.closed || this.pc !== pc || this._fatalReported) return false;
    this._fatalReported = true;
    this.callbacks.onError?.(reason);
    return true;
  }

  async connect(options, videoEl) {
    if (this.closed) this.lifetime = new AbortController();
    this._cancelFirstFrame?.();
    this._cancelFirstFrame = null;
    this._firstFrameReady = false;
    this._lastStallIdrMs = null;
    this.closed = false;
    this._fatalReported = false;
    this.clipboardBlobSupported = Boolean(options?.clipboardBlob);
    this.clipboardAck = Boolean(options.clipboardAck);
    this.videoEl = videoEl;
    this.remoteAudioTrack = null;
    this.audioMuted = Boolean(options?.muteAudio);
    this.prevVideoStats = null;
    this.lastAppliedJitterTargetMs = null;
    this._sentInitialStats = false;
    this._lastTelemetrySentMs = 0;
    this.jitterMode = normalizeJitterMode(options.jitterMode);
    this._lastSyncedHostJitterMode = this.jitterMode;
    this.statsAbrActive = Boolean(options?.enableAbr || options?.enableAdaptiveResolution);

    const iceServers = Array.isArray(options.iceServers) ? options.iceServers : [];
    const hasTurnServer = iceServers.some((srv) => {
      const urls = Array.isArray(srv?.urls) ? srv.urls : [srv?.urls];
      return urls.some((u) => typeof u === 'string' && /^turns?:/i.test(u));
    });
    const effectiveForceRelay = Boolean(options.forceRelay) && hasTurnServer;
    const rtcConfig = { iceServers };
    if (effectiveForceRelay) {
      rtcConfig.iceTransportPolicy = 'relay';
    }

    const pc = new RTCPeerConnection(rtcConfig);
    this.pc = pc;
    this.remoteStream = new MediaStream();

    if (videoEl) {
      this._detachVideoPlaybackListeners();
      videoEl.srcObject = this.remoteStream;
      videoEl.autoplay = true;
      videoEl.playsInline = true;
      if (typeof videoEl.setAttribute === 'function') {
        videoEl.setAttribute('playsinline', '');
        videoEl.setAttribute('webkit-playsinline', '');
      }
      try {
        if ('disablePictureInPicture' in videoEl) videoEl.disablePictureInPicture = true;
        if ('disableRemotePlayback' in videoEl) videoEl.disableRemotePlayback = true;
      } catch (_) {}
      videoEl.muted = Boolean(options.muteAudio);
      if (typeof videoEl.addEventListener === 'function') {
        this._videoPlaybackHandler = () => {
          if (this.closed || this.videoEl !== videoEl) return;
          if (videoEl.paused) {
            this.ensureVideoPlayback();
          }
        };
        videoEl.addEventListener('loadedmetadata', this._videoPlaybackHandler);
        videoEl.addEventListener('canplay', this._videoPlaybackHandler);
      }
      this._attachVideoResizeObserver(videoEl);
    }

    pc.ontrack = (event) => {
      if (!this.remoteStream) return;
      const track = event.track;
      if (track?.kind === 'video' && event.receiver) {
        this._applyVideoJitterBufferTarget(event.receiver, jitterTargetForMode(this.jitterMode));
      }
      if (track?.kind === 'audio') {
        this.remoteAudioTrack = track;
        if (typeof track.enabled === 'boolean') {
          try {
            track.enabled = !this.audioMuted;
          } catch (_) {}
        }
      }
      const shouldAttachTrack = Boolean(track) && (track.kind !== 'audio' || !this.audioMuted);
      if (shouldAttachTrack && !this.remoteStream.getTracks().some((t) => t.id === track.id)) {
        this.remoteStream.addTrack(track);
        if (track.kind === 'video') this._watchFirstFrame();
      }
      if (this.videoEl && (track?.kind === 'video' || this.videoEl.paused)) {
        this.ensureVideoPlayback();
      }
    };

    pc.onconnectionstatechange = () => {
      if (this.closed || this.pc !== pc) return;
      const state = pc.connectionState;
      this.callbacks.onStateChange?.(state);
      if (state === 'failed' || state === 'closed') {
        this._fatalReported = true;
      }
    };

    pc.oniceconnectionstatechange = () => {
      if (this.closed || this.pc !== pc) return;
      const iceState = pc.iceConnectionState;
      if (iceState === 'failed' || iceState === 'closed') {
        this._reportFatalDisconnect(`WebRTC ICE connection ${iceState}`, pc);
      }
    };

    // 1. Add video transceiver (recvonly)
    const videoTransceiver = pc.addTransceiver('video', { direction: 'recvonly' });
    preferVideoCodec(videoTransceiver, options.codec);

    // 2. Add audio transceiver (sendrecv with mic if requested & available, else recvonly)
    let micActive = false;
    if (options.enableMic && navigator.mediaDevices?.getUserMedia) {
      try {
        const stream = await navigator.mediaDevices.getUserMedia({
          audio: {
            echoCancellation: true,
            noiseSuppression: true,
            autoGainControl: true,
          },
          video: false,
        });
        if (this.closed || this.pc !== pc) {
          for (const track of stream.getTracks()) {
            try {
              track.stop();
            } catch (_) {}
          }
          return null;
        }
        this.micStream = stream;
        const micTrack = this.micStream.getAudioTracks()[0];
        if (micTrack) {
          pc.addTransceiver(micTrack, { direction: 'sendrecv', streams: [this.micStream] });
          micActive = true;
        }
      } catch (err) {
        if (this.closed || this.pc !== pc) {
          return null;
        }
        console.warn('[play] Microphone unavailable, falling back to recvonly audio:', err);
        this.callbacks.onWarning?.('Microphone permission denied or unavailable; continuing without mic.');
      }
    }
    if (this.closed || this.pc !== pc) {
      return null;
    }
    if (!micActive) {
      pc.addTransceiver('audio', { direction: 'recvonly' });
    }

    // 3. Create DataChannels BEFORE createOffer()
    const controlChannel = pc.createDataChannel('control', { ordered: true });
    this.controlChannel = controlChannel;
    controlChannel.binaryType = 'arraybuffer';
    controlChannel.onopen = () => {
      if (this.closed || this.controlChannel !== controlChannel) return;
      this._confirmFirstFrame();
      this._syncHostJitterMode();
      this.callbacks.onChannelReady?.('control');
    };
    controlChannel.onmessage = (event) => {
      if (this.closed || this.controlChannel !== controlChannel) return;
      this._handleControlMessage(event.data);
    };
    controlChannel.onerror = (event) => {
      if (this.closed || this.controlChannel !== controlChannel) return;
      console.warn('[play] Control DataChannel error:', event);
    };
    controlChannel.onclose = () => {
      if (this.closed || this.controlChannel !== controlChannel || this._fatalReported) return;
      this._fatalReported = true;
      console.warn('[play] Control DataChannel closed unexpectedly');
      this.callbacks.onChannelClose?.('control');
    };

    const motionChannel = pc.createDataChannel('motion', {
      ordered: false,
      maxRetransmits: 0,
    });
    this.motionChannel = motionChannel;
    motionChannel.binaryType = 'arraybuffer';
    motionChannel.onopen = () => {
      if (this.closed || this.motionChannel !== motionChannel) return;
      this.callbacks.onChannelReady?.('motion');
    };
    motionChannel.onerror = (event) => {
      if (this.closed || this.motionChannel !== motionChannel) return;
      console.warn('[play] Motion DataChannel error:', event);
    };
    motionChannel.onclose = () => {
      if (this.closed || this.motionChannel !== motionChannel) return;
      console.warn('[play] Motion DataChannel closed unexpectedly');
      this.callbacks.onChannelClose?.('motion');
    };

    // 4. Create offer and wait briefly for local ICE candidate gathering
    const offer = await pc.createOffer();
    if (this.closed || this.pc !== pc) {
      return null;
    }
    await pc.setLocalDescription(offer);
    if (this.closed || this.pc !== pc) {
      return null;
    }
    await waitForIceGathering(
      pc,
      iceServers.length > 0 ? ICE_GATHER_TIMEOUT_EXTERNAL_MS : ICE_GATHER_TIMEOUT_MS,
      {
        hasExternalIce: iceServers.length > 0,
        hasTurn: hasTurnServer,
        forceRelay: effectiveForceRelay,
      }
    );

    if (this.closed || this.pc !== pc) {
      return null;
    }

    // 5. Exchange SDP with Mizar signaling endpoint
    const payload = buildOfferPayload(options, pc.localDescription.sdp, {
      micActive,
      effectiveForceRelay,
      clientId: options.clientId,
    });

    // Keep reading a late answer after cancellation so we can stop its host session.
    const offerReq = createRequestTimeoutSignal(OFFER_TIMEOUT_MS);
    let res;
    try {
      res = await postJson('/api/webrtc/offer', payload, {
        signal: offerReq.signal,
        headers: { Accept: 'application/json' },
      });
    } finally {
      offerReq.cleanup();
    }

    if (!res.ok) {
      let detail = `Signaling failed (${res.status})`;
      try {
        const body = await res.json();
        if (body?.error) detail = body.error;
      } catch (_) {
        // ignore parse failure
      }
      await this.disconnect({ notifyServer: false });
      throw new Error(detail);
    }

    const answer = await res.json();
    if (this.closed || this.pc !== pc) {
      if (answer?.sessionId) {
        await this._notifyServerStop(answer.sessionId);
      }
      return null;
    }
    if (!answer?.sdp || !answer?.sessionId) {
      await this.disconnect({ notifyServer: false });
      throw new Error('Invalid signaling answer from host');
    }

    this.sessionId = answer.sessionId;
    this.negotiated = answer.negotiated || null;

    try {
      await pc.setRemoteDescription({
        type: answer.type || 'answer',
        sdp: answer.sdp,
      });
    } catch (err) {
      await this.disconnect({ notifyServer: true });
      throw err;
    }

    if (this.closed || this.pc !== pc) {
      return null;
    }

    this._startStatsLoop();
    return {
      sessionId: this.sessionId,
      negotiated: this.negotiated,
    };
  }

  _handleControlMessage(data) {
    if (typeof data !== 'string') return;
    let msg;
    try {
      msg = JSON.parse(data);
    } catch (_) {
      return;
    }
    if (!msg || typeof msg.type !== 'string') return;

    if (msg.type === 'clipboard_ack') {
      this._clipboardPending.get(msg.requestId)?.(msg.ok === true);
    } else if (msg.type === 'clipboard_text' && typeof msg.text === 'string') {
      this.callbacks.onClipboardText?.(msg.text, Number(msg.token) || 0);
    } else if (msg.type === 'clipboard_png' && typeof msg.base64 === 'string') {
      this.callbacks.onClipboardPng?.(msg.base64, Number(msg.token) || 0);
    } else if (msg.type === 'clipboard_file_offer') {
      const offer = parseClipboardFileOffer(msg.offer);
      if (offer) {
        this.callbacks.onClipboardFileOffer?.(offer);
      }
    } else if (msg.type === 'clipboard_ref') {
      void this._handleClipboardRef(msg);
    } else if (msg.type === 'resized') {
      if (msg.ok && this.negotiated) {
        const next = { ...this.negotiated };
        if (msg.width > 0 && msg.height > 0) {
          next.width = msg.width;
          next.height = msg.height;
        }
        if (typeof msg.scale === 'number' && msg.scale >= 1.0 && msg.scale <= 2.0) {
          next.scale = msg.scale;
        }
        this.negotiated = next;
      }
      this.callbacks.onResized?.(msg);
    } else if (msg.type === 'fps_cap') {
      this.callbacks.onFpsCapChanged?.(msg);
    } else if (msg.type === 'bitrate') {
      if (msg.bitrateKbps > 0 && this.negotiated) {
        this.negotiated = { ...this.negotiated, bitrateKbps: msg.bitrateKbps };
      }
      this.callbacks.onBitrateChanged?.(msg);
    } else if (msg.type === 'abr') {
      this.callbacks.onAbrChanged?.(msg);
    } else if (msg.type === 'adaptive_resolution') {
      this.callbacks.onAdaptiveResolutionChanged?.(msg);
    } else if (msg.type === 'display_switched') {
      this.callbacks.onDisplaySwitched?.(msg);
    } else if (msg.type === 'displays') {
      this.callbacks.onDisplaysChanged?.(msg);
    } else if (msg.type === 'host_cursor') {
      this.callbacks.onHostCursorChanged?.(msg);
    } else if (msg.type === 'cursor_mode') {
      this.callbacks.onCursorModeChanged?.(msg);
    } else if (msg.type === 'cursor_shape') {
      this.callbacks.onCursorShape?.(msg);
    }
  }

  _maxControlMessageBytes() {
    const raw = this.pc?.sctp?.maxMessageSize;
    if (typeof raw === 'number' && Number.isFinite(raw) && raw > 0) {
      return raw;
    }
    return DEFAULT_MAX_SCTP_MESSAGE_SIZE;
  }

  sendControlBinary(bytes) {
    if (!this.controlChannel || this.controlChannel.readyState !== 'open') return false;
    try {
      this.controlChannel.send(bytes);
      return true;
    } catch (err) {
      console.warn('[play] Failed to send control binary packet:', err);
      return false;
    }
  }

  sendMotionBinary(bytes) {
    if (!this.motionChannel || this.motionChannel.readyState !== 'open') return false;
    if (this.motionChannel.bufferedAmount > MOTION_BUFFER_HIGH_WATER) return false;
    try {
      this.motionChannel.send(bytes);
      return true;
    } catch (_) {
      return false;
    }
  }

  sendControlJson(obj) {
    if (!this.controlChannel || this.controlChannel.readyState !== 'open') return false;
    let payload;
    try {
      payload = JSON.stringify(obj);
    } catch (err) {
      console.warn('[play] Failed to serialize control JSON:', err);
      return false;
    }
    const byteLen = utf8ByteLength(payload);
    const maxBytes = this._maxControlMessageBytes();
    if (byteLen > maxBytes) {
      console.warn(
        `[play] Control JSON (${obj?.type || 'unknown'}) exceeds SCTP maxMessageSize (${byteLen} > ${maxBytes} bytes); message dropped.`
      );
      return false;
    }
    const buffered = this.controlChannel.bufferedAmount || 0;
    if (buffered > CONTROL_BUFFER_HIGH_WATER || buffered + byteLen > CONTROL_BUFFER_HIGH_WATER * 2) {
      console.warn(
        `[play] Control DataChannel backpressure high (${buffered} bytes buffered); dropping ${obj?.type || 'unknown'} message.`
      );
      return false;
    }
    try {
      this.controlChannel.send(payload);
      return true;
    } catch (err) {
      console.warn(`[play] Failed to send control JSON (${obj?.type || 'unknown'}):`, err);
      return false;
    }
  }

  requestIdr() {
    return this.sendControlJson({ type: 'idr' });
  }

  requestResize(width, height, scale) {
    const payload = { type: 'resize', width, height };
    if (typeof scale === 'number' && Number.isFinite(scale) && scale >= 1.0 && scale <= 2.0) {
      payload.scale = scale;
    }
    return this.sendControlJson(payload);
  }

  setScale(scale) {
    const parsed = Number(scale);
    if (!Number.isFinite(parsed) || parsed < 1.0 || parsed > 2.0) return false;
    return this.sendControlJson({ type: 'set_scale', scale: parsed });
  }

  setBitrate(bitrateKbps) {
    return this.sendControlJson({ type: 'set_bitrate', bitrateKbps: Math.round(bitrateKbps) });
  }

  setFpsCap(fps) {
    const parsed = Math.round(Number(fps) || 0);
    return this.sendControlJson({ type: 'set_fps_cap', fps: Math.max(0, parsed) });
  }

  setAbr(enabled) {
    return this.sendControlJson({ type: 'set_abr', enabled: Boolean(enabled) });
  }

  setAdaptiveResolution(enabled) {
    return this.sendControlJson({ type: 'set_adaptive_resolution', enabled: Boolean(enabled) });
  }

  switchDisplay(index) {
    return this.sendControlJson({ type: 'switch_display', index: Number(index) });
  }

  requestDisplays() {
    return this.sendControlJson({ type: 'list_displays' });
  }

  sendHostAction(action) {
    const normalized = typeof action === 'string' ? action.trim() : '';
    if (!normalized) return false;
    return this.sendControlJson({ type: 'host_action', action: normalized });
  }

  setHostCursor(enabled) {
    return this.sendControlJson({ type: 'set_host_cursor', enabled: Boolean(enabled) });
  }

  setCursorMode(mode, syncShape = mode === 'local', cursorScale = 1) {
    const normalized = mode === 'local' ? 'local' : 'remote';
    const rawScale = Number(cursorScale);
    const scale = Number.isFinite(rawScale) ? Math.max(1, Math.min(3, Math.round(rawScale))) : 1;
    return this.sendControlJson({
      type: 'set_cursor_mode',
      mode: normalized,
      syncShape: Boolean(syncShape),
      cursorScale: scale,
    });
  }

  setAudioMuted(muted) {
    this.audioMuted = Boolean(muted);
    if (this.videoEl) {
      this.videoEl.muted = this.audioMuted;
    }
    const stream = this.remoteStream;
    const track = this.remoteAudioTrack;
    if (!stream || !track) return;
    const tracks = typeof stream.getTracks === 'function' ? stream.getTracks() : [];
    const attached = tracks.some((t) => t === track || t.id === track.id);
    if (typeof track.enabled === 'boolean') {
      try {
        track.enabled = !this.audioMuted;
      } catch (_) {}
    }
    if (this.audioMuted) {
      if (attached && typeof stream.removeTrack === 'function') {
        try {
          stream.removeTrack(track);
        } catch (_) {}
      }
    } else if (!attached && track.readyState !== 'ended' && typeof stream.addTrack === 'function') {
      try {
        stream.addTrack(track);
      } catch (_) {}
    }
  }

  hasMic() {
    return Boolean(this.micStream?.getAudioTracks().length);
  }

  setMicMuted(muted) {
    const tracks = this.micStream?.getAudioTracks() || [];
    for (const track of tracks) {
      track.enabled = !muted;
    }
    return tracks.length > 0;
  }

  async _handleClipboardRef(msg) {
    if (this.closed) return;
    const id = typeof msg?.id === 'string' ? msg.id : '';
    const mime = typeof msg?.mime === 'string' ? msg.mime : '';
    const size = Number(msg?.size) || 0;
    const token = Number(msg?.token) || 0;
    if (!CLIPBOARD_BLOB_ID_RE.test(id) || !mime || size <= 0 || size > CLIPBOARD_MAX_BLOB_BYTES) {
      return;
    }
    const essence = mime.split(';')[0].trim().toLowerCase();
    const isText = essence.startsWith('text/');
    const isPng = essence === 'image/png';
    const isOffer = essence === CLIPBOARD_FILE_OFFER_MIME;
    if (!isText && !isPng && !isOffer) return;

    try {
      const res = await fetch(`/api/webrtc/clipboard/blob/${encodeURIComponent(id)}`, {
        method: 'GET',
        credentials: 'same-origin',
        cache: 'no-store',
        signal: this.lifetime.signal,
      });
      if (!res.ok || this.closed) return;
      if (isText) {
        const text = await res.text();
        if (!this.closed) {
          this.callbacks.onClipboardText?.(text, token);
        }
      } else if (isPng) {
        const blob = await res.blob();
        if (this.closed) return;
        if (this.callbacks.onClipboardPngBlob) {
          this.callbacks.onClipboardPngBlob(blob, token);
        } else if (this.callbacks.onClipboardPng && typeof FileReader !== 'undefined') {
          const base64 = await new Promise((resolve, reject) => {
            const reader = new FileReader();
            reader.onloadend = () => {
              const s = String(reader.result || '');
              const idx = s.indexOf(',');
              resolve(idx >= 0 ? s.slice(idx + 1) : s);
            };
            reader.onerror = reject;
            reader.readAsDataURL(blob);
          });
          if (!this.closed && base64) {
            this.callbacks.onClipboardPng(base64, token);
          }
        }
      } else if (isOffer) {
        const rawOffer = await res.json();
        const offer = parseClipboardFileOffer(rawOffer);
        if (!this.closed && offer) {
          this.callbacks.onClipboardFileOffer?.(offer);
        }
      }
    } catch (err) {
      console.warn('[play] Failed to fetch clipboard blob ref:', err);
    }
  }

  async _uploadClipboardBlob(body, mime) {
    const res = await fetch('/api/webrtc/clipboard/blob', {
      signal: this.lifetime.signal,
      method: 'POST',
      credentials: 'same-origin',
      headers: {
        'Content-Type': 'application/octet-stream',
        'X-Clipboard-Mime': mime,
        ...getCsrfHeaders(),
      },
      body,
    });
    if (!res.ok) {
      throw new Error(`Clipboard blob upload failed (HTTP ${res.status})`);
    }
    const data = await res.json();
    const id = typeof data?.id === 'string' ? data.id : '';
    const size = Number(data?.size) || 0;
    if (!CLIPBOARD_BLOB_ID_RE.test(id) || size <= 0) {
      throw new Error('Invalid clipboard blob upload response');
    }
    return { id, size };
  }

  _sendClipboard(message) {
    if (!this.clipboardAck) return this.sendControlJson(message);
    const requestId = ++this._clipboardSequence;
    return new Promise((resolve) => {
      const finish = (ok) => {
        clearTimeout(timer);
        this._clipboardPending.delete(requestId);
        resolve(ok);
      };
      const timer = setTimeout(() => finish(false), 5000);
      this._clipboardPending.set(requestId, finish);
      if (!this.sendControlJson({ ...message, requestId })) finish(false);
    });
  }

  sendClipboardText(text) {
    if (typeof text !== 'string') return false;
    const byteLen = utf8ByteLength(text);
    if (byteLen <= CLIPBOARD_INLINE_THRESHOLD_BYTES || !this.clipboardBlobSupported) {
      return this._sendClipboard({ type: 'clipboard_text', text });
    }
    if (byteLen > CLIPBOARD_MAX_BLOB_BYTES) return false;
    const body = utf8Encoder ? utf8Encoder.encode(text) : text;
    return this._uploadClipboardBlob(body, 'text/plain;charset=utf-8')
      .then(({ id, size }) => {
        if (this.closed) return false;
        return this._sendClipboard({
          type: 'clipboard_ref',
          id,
          mime: 'text/plain;charset=utf-8',
          size,
        });
      })
      .catch((err) => {
        console.warn('[play] Clipboard text blob offload failed:', err);
        return false;
      });
  }

  sendClipboardPngBlob(blob) {
    if (!blob || typeof blob.size !== 'number' || blob.size <= 0 || blob.size > CLIPBOARD_MAX_BLOB_BYTES) {
      return false;
    }
    if (blob.size > CLIPBOARD_INLINE_THRESHOLD_BYTES && this.clipboardBlobSupported) {
      return this._uploadClipboardBlob(blob, 'image/png')
        .then(({ id, size }) => {
          if (this.closed) return false;
          return this._sendClipboard({
            type: 'clipboard_ref',
            id,
            mime: 'image/png',
            size,
          });
        })
        .catch((err) => {
          console.warn('[play] Clipboard PNG blob offload failed:', err);
          return false;
        });
    }
    if (typeof FileReader === 'undefined') return false;
    return new Promise((resolve) => {
      const reader = new FileReader();
      reader.onloadend = () => {
        const s = String(reader.result || '');
        const idx = s.indexOf(',');
        const base64 = idx >= 0 ? s.slice(idx + 1) : s;
        resolve(base64 ? this._sendClipboard({ type: 'clipboard_png', base64 }) : false);
      };
      reader.onerror = () => resolve(false);
      reader.readAsDataURL(blob);
    });
  }

  sendClipboardPng(base64) {
    if (typeof base64 !== 'string' || base64.length === 0) return false;
    const approxBytes = Math.floor((base64.length * 3) / 4);
    if (approxBytes <= CLIPBOARD_INLINE_THRESHOLD_BYTES || !this.clipboardBlobSupported) {
      return this._sendClipboard({ type: 'clipboard_png', base64 });
    }
    if (approxBytes > CLIPBOARD_MAX_BLOB_BYTES || typeof atob !== 'function') return false;
    try {
      const binary = atob(base64);
      const bytes = new Uint8Array(binary.length);
      for (let i = 0; i < binary.length; i++) {
        bytes[i] = binary.charCodeAt(i);
      }
      return this._uploadClipboardBlob(bytes, 'image/png')
        .then(({ id, size }) => {
          if (this.closed) return false;
          return this._sendClipboard({
            type: 'clipboard_ref',
            id,
            mime: 'image/png',
            size,
          });
        })
        .catch((err) => {
          console.warn('[play] Clipboard PNG base64 blob offload failed:', err);
          return false;
        });
    } catch (_) {
      return false;
    }
  }

  getConnectionHealth() {
    if (this.closed || !this.pc) return 'closed';
    const connState = this.pc.connectionState;
    const iceState = this.pc.iceConnectionState;
    const ctrlState = this.controlChannel?.readyState;
    if (
      connState === 'failed' ||
      connState === 'closed' ||
      iceState === 'failed' ||
      iceState === 'closed' ||
      ctrlState === 'closed' ||
      ctrlState === 'closing'
    ) {
      return 'dead';
    }
    if (connState === 'disconnected' || iceState === 'disconnected') {
      return 'disconnected';
    }
    if (connState === 'connecting' || connState === 'new') {
      return 'connecting';
    }
    return 'healthy';
  }

  _syncHostJitterMode() {
    if (this.closed || this._lastSyncedHostJitterMode === this.jitterMode) {
      return false;
    }
    const sent = this.sendControlJson({ type: 'set_jitter_mode', mode: this.jitterMode });
    if (sent) {
      this._lastSyncedHostJitterMode = this.jitterMode;
    }
    return sent;
  }

  _syncStatsPollingInterval() {
    const nextMs = resolveStatsPollingIntervalMs({
      uiVisible: this.statsUiVisible,
      abrActive: this.statsAbrActive,
    });
    if (nextMs !== this.statsIntervalMs) {
      const becameFaster = nextMs < this.statsIntervalMs;
      this.statsIntervalMs = nextMs;
      if (this.statsTimer && !this.closed) {
        this._startStatsLoop();
        if (becameFaster) {
          void this._pollStats();
        }
      }
    }
  }

  /**
   * @param {{ uiVisible?: boolean, abrActive?: boolean, jitterMode?: string }} [options]
   */
  setStatsPollingMode({ uiVisible = undefined, abrActive = undefined, jitterMode = undefined } = {}) {
    if (typeof uiVisible === 'boolean') {
      this.statsUiVisible = uiVisible;
    }
    if (typeof abrActive === 'boolean') {
      this.statsAbrActive = abrActive;
    }
    if (jitterMode === 'ultra' || jitterMode === 'balanced' || jitterMode === 'smooth') {
      if (this.jitterMode !== jitterMode) {
        this.jitterMode = jitterMode;
        const nextTarget = jitterTargetForMode(jitterMode);
        const receivers = this.pc?.getReceivers?.() || [];
        const videoReceiver = receivers.find((r) => r.track?.kind === 'video');
        if (videoReceiver) {
          this._applyVideoJitterBufferTarget(videoReceiver, nextTarget);
        }
      }
      this._syncHostJitterMode();
    }
    this._syncStatsPollingInterval();
  }

  // Cancel startup IDR retries without waiting for the 1s/5s stats poll. Either
  // the first rendered frame or the control channel may become ready first.
  _watchFirstFrame() {
    const video = this.videoEl;
    const stream = this.remoteStream;
    if (!video || this._cancelFirstFrame || this._firstFrameReady) return;
    const hasRvfc = typeof video.requestVideoFrameCallback === 'function';
    const ready = () => {
      if (this.closed || stream !== this.remoteStream) return;
      this._cancelFirstFrame = null;
      this._firstFrameReady = true;
      this._confirmFirstFrame();
    };
    if (hasRvfc) {
      const id = video.requestVideoFrameCallback(ready);
      this._cancelFirstFrame = () => video.cancelVideoFrameCallback?.(id);
    } else {
      video.addEventListener?.('loadeddata', ready, { once: true });
      this._cancelFirstFrame = () => video.removeEventListener?.('loadeddata', ready);
    }
  }

  get ready() {
    return this._firstFrameReady && !this.closed && !this._fatalReported && this.controlChannel?.readyState === 'open';
  }

  _confirmFirstFrame() {
    if (!this.ready) return;
    this.sendControlJson({ type: 'first_frame' });
    this.callbacks.onStreamReady?.();
  }

  _isStallDetectionEligible() {
    if (!this._firstFrameReady || !this.videoEl || this.videoEl.paused) return false;
    if (typeof document !== 'undefined' && document.visibilityState !== 'visible') return false;
    return this.getConnectionHealth() === 'healthy';
  }

  _startStatsLoop() {
    this._stopStatsLoop();
    this.statsIntervalMs = resolveStatsPollingIntervalMs({
      uiVisible: this.statsUiVisible,
      abrActive: this.statsAbrActive,
    });
    this.statsTimer = setInterval(() => {
      this._pollStats();
    }, this.statsIntervalMs);
  }

  _stopStatsLoop() {
    if (this.statsTimer) {
      clearInterval(this.statsTimer);
      this.statsTimer = null;
    }
  }

  async _pollStats() {
    const pc = this.pc;
    if (!pc || this.closed || this.statsInFlight) return;

    this.statsInFlight = true;
    let report;
    try {
      report = await pc.getStats();
    } catch (_) {
      this.statsInFlight = false;
      return;
    }

    try {
      if (this.closed || this.pc !== pc) return;

      /** @type {any} */
      let videoInbound = null;
      /** @type {any} */
      let selectedPair = null;
      let transportSelectedPairId = null;

      report.forEach((stat) => {
        if (stat.type === 'inbound-rtp' && stat.kind === 'video') {
          videoInbound = stat;
        } else if (stat.type === 'transport' && stat.selectedCandidatePairId) {
          transportSelectedPairId = stat.selectedCandidatePairId;
        } else if (stat.type === 'candidate-pair' && (stat.nominated || stat.state === 'succeeded')) {
          if (!selectedPair || stat.selected) {
            selectedPair = stat;
          }
        }
      });

      if (transportSelectedPairId) {
        const transportPair = report.get(transportSelectedPairId);
        if (transportPair) {
          selectedPair = transportPair;
        }
      }

    const now = performance.now();
    const rttMs = selectedPair?.currentRoundTripTime != null
      ? selectedPair.currentRoundTripTime * 1000
      : 0;
    const localCand = selectedPair?.localCandidateId ? report.get(selectedPair.localCandidateId) : null;
    const remoteCand = selectedPair?.remoteCandidateId ? report.get(selectedPair.remoteCandidateId) : null;
    const localCandidateType = localCand?.candidateType || '';
    const remoteCandidateType = remoteCand?.candidateType || '';
    const iceProtocol = (localCand?.relayProtocol || localCand?.protocol || remoteCand?.protocol || '').toLowerCase();
    let iceRoute = '';
    if (localCandidateType === 'relay' || remoteCandidateType === 'relay') {
      iceRoute = 'relay';
    } else if (
      localCandidateType === 'srflx' ||
      localCandidateType === 'prflx' ||
      remoteCandidateType === 'srflx' ||
      remoteCandidateType === 'prflx'
    ) {
      iceRoute = 'p2p';
    } else if (localCandidateType === 'host' || remoteCandidateType === 'host') {
      iceRoute = 'lan';
    }

    let fps = 0;
    let bitrateMbps = 0;
    let lossPct = 0;
    let jitterMs = 0;
    let decodeMs = 0;
    let jitterBufferMs = 0;
    let framesDropped = 0;
    let nackCount = 0;
    let pliCount = 0;
    let freezeCount = this._realFreezeCount;
    let idleFreezeCount = this._idleFreezeCount;

    if (videoInbound) {
      jitterMs = (videoInbound.jitter || 0) * 1000;
      framesDropped = videoInbound.framesDropped || 0;
      nackCount = videoInbound.nackCount || 0;
      pliCount = videoInbound.pliCount || 0;
      const rawFreezeCount = videoInbound.freezeCount || 0;
      const prev = this.prevVideoStats;
      const framesDecoded = videoInbound.framesDecoded || 0;
      const totalDecodeTime = videoInbound.totalDecodeTime || 0;
      const jbDelay = videoInbound.jitterBufferDelay || 0;
      const jbEmitted = videoInbound.jitterBufferEmittedCount || 0;
      const packetsReceived = videoInbound.packetsReceived || 0;
      const packetsLost = videoInbound.packetsLost || 0;
      const bytesReceived = videoInbound.bytesReceived || 0;

      const stallEligible = this._isStallDetectionEligible();
      const playbackInactiveNow =
        Boolean(this.videoEl?.paused) ||
        (typeof document !== 'undefined' && document.visibilityState !== 'visible');
      if (playbackInactiveNow) {
        this._lastInactivePlaybackAtMs = now;
      }
      const inactivePlaybackInWindow =
        playbackInactiveNow ||
        prev?.playbackInactive === true ||
        (this._lastInactivePlaybackAtMs !== null && now - this._lastInactivePlaybackAtMs <= PLAYBACK_INACTIVE_GRACE_MS);

      if (prev) {
        const dtSec = Math.max((videoInbound.timestamp - prev.timestamp) / 1000, 0.001);
        const dFrames = Math.max(0, framesDecoded - prev.framesDecoded);
        const dDecode = Math.max(0, totalDecodeTime - prev.totalDecodeTime);
        const dJbDelay = Math.max(0, jbDelay - (prev.jbDelay || 0));
        const dJbEmitted = Math.max(0, jbEmitted - (prev.jbEmitted || 0));
        const dRecv = Math.max(0, packetsReceived - prev.packetsReceived);
        const dLost = Math.max(0, packetsLost - prev.packetsLost);
        const dBytes = Math.max(0, bytesReceived - (prev.bytesReceived || 0));
        const dDrop = Math.max(0, framesDropped - (prev.framesDropped || 0));
        const dNack = Math.max(0, nackCount - (prev.nackCount || 0));
        const dPli = Math.max(0, pliCount - (prev.pliCount || 0));
        const dRawFreeze = Math.max(0, rawFreezeCount - (prev.rawFreezeCount || 0));

        fps = videoInbound.framesPerSecond != null ? videoInbound.framesPerSecond : dFrames / dtSec;
        bitrateMbps = (dBytes * 8) / (dtSec * 1_000_000);
        decodeMs = dFrames > 0 ? (dDecode / dFrames) * 1000 : 0;
        jitterBufferMs = dJbEmitted > 0 ? (dJbDelay / dJbEmitted) * 1000 : 0;
        const jitterBufferDeltaMs = Math.max(0, jitterBufferMs - (prev.jitterBufferMs || 0));
        const totalPkts = dRecv + dLost;
        lossPct = totalPkts > 0 ? (dLost / totalPkts) * 100 : 0;

        const decoderStalled = dRecv >= STALL_MIN_PACKETS && dFrames === 0;
        const { realDelta, idleDelta } = classifyFreezeDelta({
          deltaRawFreezes: dRawFreeze,
          firstFrameReady: this._firstFrameReady,
          inactivePlayback: inactivePlaybackInWindow,
          packetsLostDelta: dLost,
          framesDroppedDelta: dDrop,
          pliDelta: dPli,
          nackDelta: dNack,
          jitterBufferMs,
          jitterBufferDeltaMs,
          decodeMs,
          decoderStalled,
        });
        this._realFreezeCount += realDelta;
        this._idleFreezeCount += idleDelta;

        // Lightweight stalled-decoder fallback inside the single stats loop:
        // packets arriving (>=30) with zero decoded frames while visible, playing, and healthy.
        const pollGapMs = prev.now != null ? now - prev.now : 0;
        if (
          stallEligible &&
          prev.stallEligible &&
          packetsReceived >= prev.packetsReceived &&
          framesDecoded >= prev.framesDecoded &&
          pollGapMs >= 0 &&
          pollGapMs <= this.statsIntervalMs + 2000 &&
          decoderStalled &&
          (this._lastStallIdrMs === null || now - this._lastStallIdrMs >= STALL_IDR_COOLDOWN_MS)
        ) {
          if (this.requestIdr()) {
            this._lastStallIdrMs = now;
          }
        }
      } else if (videoInbound.framesPerSecond != null) {
        fps = videoInbound.framesPerSecond;
      }

      freezeCount = this._realFreezeCount;
      idleFreezeCount = this._idleFreezeCount;

      this.prevVideoStats = {
        timestamp: videoInbound.timestamp,
        now,
        stallEligible,
        playbackInactive: playbackInactiveNow,
        framesDecoded,
        totalDecodeTime,
        jbDelay,
        jbEmitted,
        jitterBufferMs,
        packetsReceived,
        packetsLost,
        bytesReceived,
        framesDropped,
        nackCount,
        pliCount,
        rawFreezeCount,
      };
    }

    const dpr = typeof window !== 'undefined' ? (window.devicePixelRatio || 1) : 1;
    const videoWidth = this.videoEl?.videoWidth || videoInbound?.frameWidth || 0;
    const videoHeight = this.videoEl?.videoHeight || videoInbound?.frameHeight || 0;
    let renderWidth = 0;
    let renderHeight = 0;
    const customRender = this.callbacks.getRenderDimensions?.();
    if (customRender && customRender.width > 0 && customRender.height > 0) {
      renderWidth = Math.round(customRender.width);
      renderHeight = Math.round(customRender.height);
    } else if (this.videoEl) {
      let cw = this._cachedVideoRect.width;
      let ch = this._cachedVideoRect.height;
      if ((cw <= 0 || ch <= 0) && typeof this.videoEl.getBoundingClientRect === 'function') {
        const rect = this.videoEl.getBoundingClientRect();
        cw = rect.width || 0;
        ch = rect.height || 0;
        this._cachedVideoRect = { width: cw, height: ch };
      }
      const fitMode = this.callbacks.getVideoFitMode?.() || this.videoEl.style?.objectFit || 'contain';
      const content = computeVideoContentRect(cw, ch, videoWidth, videoHeight, fitMode);
      renderWidth = Math.round(content.width * dpr);
      renderHeight = Math.round(content.height * dpr);
    }

    const summary = {
      rttMs: round1(rttMs),
      lossPct: round1(lossPct),
      jitterMs: round1(jitterMs),
      decodeMs: round1(decodeMs),
      jitterBufferMs: round1(jitterBufferMs),
      framesDropped,
      nackCount,
      pliCount,
      freezeCount,
      idleFreezeCount,
      fps: round1(fps),
      bitrateMbps: round1(bitrateMbps),
      videoWidth,
      videoHeight,
      renderWidth,
      renderHeight,
      dpr: Math.round(dpr * 100) / 100,
      iceRoute,
      localCandidateType,
      remoteCandidateType,
      iceProtocol,
    };

      if (this.statsUiVisible || !this._sentInitialStats) {
        this._sentInitialStats = true;
        this.callbacks.onStats?.(summary);
      }
      if (
        this.statsAbrActive ||
        this._lastTelemetrySentMs === 0 ||
        this.statsIntervalMs >= STATS_TELEMETRY_IDLE_MS ||
        now - this._lastTelemetrySentMs >= STATS_TELEMETRY_IDLE_MS - STATS_TELEMETRY_JITTER_TOLERANCE_MS
      ) {
        this._lastTelemetrySentMs = now;
        this.sendControlJson({ type: 'stats', ...summary });
      }
    } finally {
      this.statsInFlight = false;
    }
  }

  _applyVideoJitterBufferTarget(receiver, targetMs) {
    if (!receiver || targetMs === null || targetMs === undefined || targetMs === this.lastAppliedJitterTargetMs) {
      return false;
    }
    const hasJbTarget = 'jitterBufferTarget' in receiver;
    const hasPlayoutHint = 'playoutDelayHint' in receiver;
    if (!hasJbTarget && !hasPlayoutHint) return false;

    const isAuto = targetMs === 'auto';
    let applied = false;
    if (hasJbTarget) {
      try {
        receiver.jitterBufferTarget = isAuto ? null : targetMs;
        applied = true;
      } catch (_) {
        // Fall back to legacy playoutDelayHint if jitterBufferTarget fails
      }
    }
    if (!applied && hasPlayoutHint) {
      try {
        receiver.playoutDelayHint = isAuto ? null : targetMs / 1000;
        applied = true;
      } catch (_) {
        // Ignore browser-specific playoutDelayHint validation errors
      }
    }
    if (applied) {
      this.lastAppliedJitterTargetMs = targetMs;
    }
    return applied;
  }

  async disconnect({ beacon = false, notifyServer = true } = {}) {
    this.closed = true;
    this.lifetime.abort();
    for (const finish of this._clipboardPending.values()) finish(false);
    this._cancelFirstFrame?.();
    this._cancelFirstFrame = null;
    this._firstFrameReady = false;
    this._lastStallIdrMs = null;
    this._lastInactivePlaybackAtMs = null;
    this._realFreezeCount = 0;
    this._idleFreezeCount = 0;
    this._stopStatsLoop();

    const sid = this.sessionId;
    this.sessionId = null;

    if (this.controlChannel) {
      try {
        this.controlChannel.onopen = null;
        this.controlChannel.onmessage = null;
        this.controlChannel.onerror = null;
        this.controlChannel.onclose = null;
        this.controlChannel.close();
      } catch (_) {}
      this.controlChannel = null;
    }
    if (this.motionChannel) {
      try {
        this.motionChannel.onopen = null;
        this.motionChannel.onerror = null;
        this.motionChannel.onclose = null;
        this.motionChannel.close();
      } catch (_) {}
      this.motionChannel = null;
    }
    if (this.pc) {
      try {
        this.pc.ontrack = null;
        this.pc.onconnectionstatechange = null;
        this.pc.oniceconnectionstatechange = null;
        this.pc.close();
      } catch (_) {}
      this.pc = null;
    }
    if (this.micStream) {
      for (const track of this.micStream.getTracks()) {
        track.stop();
      }
      this.micStream = null;
    }
    this._detachVideoPlaybackListeners();
    if (this.videoEl) {
      this.videoEl.srcObject = null;
    }
    this.remoteStream = null;
    this.remoteAudioTrack = null;
    this.lastAppliedJitterTargetMs = null;
    this.statsInFlight = false;

    if (notifyServer && sid) {
      await this._notifyServerStop(sid, { beacon });
    }
  }
}
