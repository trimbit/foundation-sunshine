import { CURSOR_MODE_REMOTE, normalizeCursorMode } from './cursor_controller.js';

export const PLAY_SETTINGS_STORAGE_KEY = 'mizar.play.settings.v1';
export const HUD_POS_STORAGE_KEY = 'mizar.play.hudPos.v1';
export const PLAY_SCENE_PRESETS_STORAGE_KEY = 'mizar.play.scenePresets.v1';
export const PLAY_BACKUP_SCHEMA = 'mizar-play-backup';
export const BITRATE_MIN_MBPS = 1;
export const BITRATE_MAX_MBPS = 500;
export const VIDEO_FIT_MODES = ['contain', 'cover', 'fill'];
export const TOUCH_MODES = ['ios', 'direct', 'trackpad'];
export const SCALE_MIN = 1.0;
export const SCALE_MAX = 2.0;
export const SHARPNESS_MIN = 0;
export const SHARPNESS_MAX = 0.75;
export const TRACKPAD_SENS_MIN = 0.6;
export const TRACKPAD_SENS_MAX = 3.0;

export const BUILTIN_SCENE_PRESETS = [
  {
    id: 'lan_hd',
    builtin: true,
    i18nKey: 'play.preset_lan_hd',
    patch: {
      resolution: '2560x1440',
      fps: 60,
      bitrateMbps: 60,
      codec: 'auto',
      jitterMode: 'ultra',
      enableAbr: false,
      enableAdaptiveResolution: false,
    },
  },
  {
    id: 'esports_144',
    builtin: true,
    i18nKey: 'play.preset_esports_144',
    patch: {
      resolution: '2560x1440',
      fps: 144,
      bitrateMbps: 100,
      codec: 'auto',
      jitterMode: 'ultra',
      enableAbr: false,
      enableAdaptiveResolution: false,
    },
  },
  {
    id: 'mobile_saver',
    builtin: true,
    i18nKey: 'play.preset_mobile_saver',
    patch: {
      resolution: '1280x720',
      fps: 60,
      bitrateMbps: 6,
      codec: 'auto',
      jitterMode: 'balanced',
      enableAbr: true,
      enableAdaptiveResolution: true,
    },
  },
];

export const HIDPI_SCALE_OPTIONS = [
  { value: 1.0, label: '1.0×', preLabel: '1.0× (Native)' },
  { value: 1.25, label: '1.25×', preLabel: '1.25×' },
  { value: 1.333333, label: '1.33×', preLabel: '1.33× (4:3 Retina)' },
  { value: 1.5, label: '1.5×', preLabel: '1.5×' },
  { value: 1.75, label: '1.75×', preLabel: '1.75×' },
  { value: 2.0, label: '2.0×', preLabel: '2.0× (2× Retina)' },
];

export const RESOLUTION_MIN_WIDTH = 640;
export const RESOLUTION_MAX_WIDTH = 7680;
export const RESOLUTION_MIN_HEIGHT = 360;
export const RESOLUTION_MAX_HEIGHT = 4320;
export const PORTRAIT_SPLIT_TOP_OFFSET_PX = 52;
export const PORTRAIT_SPLIT_HEIGHT_RATIO = 0.58;

export const RESOLUTION_PRESETS = [
  { value: '1280x720', label: '1280×720 (720p)' },
  { value: '1920x1080', label: '1920×1080 (1080p)' },
  { value: '2560x1080', label: '2560×1080 (21:9)' },
  { value: '2560x1440', label: '2560×1440 (1440p)' },
  { value: '3440x1440', label: '3440×1440 (21:9)' },
  { value: '3840x2160', label: '3840×2160 (4K)' },
];

export const FPS_OPTIONS = [30, 60, 90, 120, 144];
export const FPS_MIN = 15;
export const FPS_MAX = 500;
export const DEFAULT_FPS = 60;
export const BACKGROUND_FPS_MODES = ['off', 'hidden', 'blur'];
export const BACKGROUND_FPS_OPTIONS = [1, 5, 10, 15, 30];
export const DEFAULT_BACKGROUND_FPS_MODE = 'off';
export const DEFAULT_BACKGROUND_FPS = 10;
export const PACKETSIZE_OPTIONS = [0, 1024, 1150, 1200, 1392];
export const AUDIO_BITRATE_OPTIONS = [32, 48, 64, 96, 128, 192];
export const AUDIO_PTIME_OPTIONS = [10, 20, 40];
export const SHARPNESS_PRESETS = [0, 0.35, 0.55, 0.75];
export const SCREEN_MODE_OPTIONS = [-1, 0, 1, 2, 3, 4];
export const HUD_DOCK_EDGES = ['none', 'left', 'right', 'top', 'bottom'];
export const HUD_ORIENTATIONS = ['portrait', 'landscape'];

export const STICKY_MOD_VKS = {
  cmd: 0x5b,
  ctrl: 0xa2,
  alt: 0xa4,
  shift: 0xa0,
};

export const MACOS_HIDPI_MIN_LOGICAL_LONG = 800;
export const MACOS_HIDPI_MIN_LOGICAL_SHORT = 525;

export function computeMacOsMaxHidpiScale(width, height) {
  const w = Number(width) || 0;
  const h = Number(height) || 0;
  if (w <= 0 || h <= 0) return SCALE_MAX;
  const landscape = w >= h;
  const minW = landscape ? MACOS_HIDPI_MIN_LOGICAL_LONG : MACOS_HIDPI_MIN_LOGICAL_SHORT;
  const minH = landscape ? MACOS_HIDPI_MIN_LOGICAL_SHORT : MACOS_HIDPI_MIN_LOGICAL_LONG;
  if (Math.round(w / SCALE_MAX) >= minW && Math.round(h / SCALE_MAX) >= minH) {
    return SCALE_MAX;
  }
  const minEvenW = minW % 2 === 0 ? minW : minW + 1;
  const minEvenH = minH % 2 === 0 ? minH : minH + 1;
  if (w <= minEvenW || h <= minEvenH) return SCALE_MIN;
  const limit = Math.min(w / minEvenW, h / minEvenH);
  if (!Number.isFinite(limit) || limit <= SCALE_MIN + 1e-4) return SCALE_MIN;
  return Math.min(SCALE_MAX, limit);
}

export function snapScaleOption(scale) {
  const s = Number(scale) || 1.0;
  const matched = HIDPI_SCALE_OPTIONS.find((opt) => Math.abs(opt.value - s) < 0.015);
  return matched ? matched.value : s;
}

export function formatScaleLabel(scale) {
  const s = Number(scale) || 1.0;
  const matched = HIDPI_SCALE_OPTIONS.find((opt) => Math.abs(opt.value - s) < 0.015);
  return matched ? matched.label : `${s.toFixed(2).replace(/\.?0+$/, '')}×`;
}

export function clampStreamFps(fps, fallback = DEFAULT_FPS, maxFps = FPS_MAX) {
  const ceiling =
    Number.isFinite(Number(maxFps)) && Number(maxFps) >= FPS_MIN
      ? Math.max(FPS_MIN, Math.min(FPS_MAX, Math.round(Number(maxFps))))
      : FPS_MAX;
  const boundedFallback = Math.max(FPS_MIN, Math.min(ceiling, Math.round(Number(fallback) || DEFAULT_FPS)));
  if (fps === '' || fps === null || fps === undefined || typeof fps === 'boolean') {
    return boundedFallback;
  }
  const n = Number(fps);
  if (!Number.isFinite(n) || n <= 0) {
    return boundedFallback;
  }
  return Math.max(FPS_MIN, Math.min(ceiling, Math.round(n)));
}

function toFinitePositiveNumber(val) {
  if (typeof val === 'boolean' || val === null || val === '') {
    return Number.NaN;
  }
  const n = Number(val);
  return Number.isFinite(n) && n > 0 ? n : Number.NaN;
}

export function resolveHostStreamLimits(serverConfig) {
  const caps = serverConfig?.capabilities;
  const rawMinKbps = toFinitePositiveNumber(caps?.minBitrateKbps);
  const rawMaxKbps = toFinitePositiveNumber(caps?.maxBitrateKbps);
  const rawMaxFps = toFinitePositiveNumber(caps?.maxFps);
  const minBitrateMbps = Number.isFinite(rawMinKbps)
    ? Math.max(BITRATE_MIN_MBPS, Math.min(BITRATE_MAX_MBPS, Math.ceil(rawMinKbps / 1000)))
    : BITRATE_MIN_MBPS;
  const maxBitrateMbps = Number.isFinite(rawMaxKbps)
    ? Math.max(minBitrateMbps, Math.min(BITRATE_MAX_MBPS, Math.floor(rawMaxKbps / 1000)))
    : BITRATE_MAX_MBPS;
  const maxFps =
    Number.isFinite(rawMaxFps) && rawMaxFps >= FPS_MIN
      ? Math.max(FPS_MIN, Math.min(FPS_MAX, Math.round(rawMaxFps)))
      : FPS_MAX;
  return { minBitrateMbps, maxBitrateMbps, maxFps };
}

export function clampFormToHostLimits(form, serverConfig) {
  if (!form || typeof form !== 'object') return;
  const { minBitrateMbps, maxBitrateMbps, maxFps } = resolveHostStreamLimits(serverConfig);
  const nextFps = clampStreamFps(form.fps, DEFAULT_FPS, maxFps);
  if (nextFps !== form.fps) {
    form.fps = nextFps;
  }
  const rawMbps = Number(form.bitrateMbps);
  const nextMbps = Math.max(
    minBitrateMbps,
    Math.min(maxBitrateMbps, Math.round(Number.isFinite(rawMbps) && rawMbps > 0 ? rawMbps : 20))
  );
  if (nextMbps !== form.bitrateMbps) {
    form.bitrateMbps = nextMbps;
  }
}

export function computeEffectiveBackgroundFpsCap({
  mode = DEFAULT_BACKGROUND_FPS_MODE,
  backgroundFps = DEFAULT_BACKGROUND_FPS,
  streamFps = DEFAULT_FPS,
  isHidden = false,
  hasFocus = true,
} = {}) {
  if (!BACKGROUND_FPS_MODES.includes(mode) || mode === 'off') {
    return 0;
  }
  const isInactive = mode === 'hidden' ? Boolean(isHidden) : Boolean(isHidden || !hasFocus);
  if (!isInactive) {
    return 0;
  }
  const target = BACKGROUND_FPS_OPTIONS.includes(Number(backgroundFps))
    ? Number(backgroundFps)
    : DEFAULT_BACKGROUND_FPS;
  const activeStreamFps =
    Number.isFinite(Number(streamFps)) && Number(streamFps) > 0
      ? Math.round(Number(streamFps))
      : DEFAULT_FPS;
  if (target >= activeStreamFps) {
    return 0;
  }
  return target;
}

export function createDefaultPlayForm({ isCoarsePointer = false } = {}) {
  return {
    appid: 0,
    displayMode: 'windowed',
    resolution: '1920x1080',
    customWidth: 1920,
    customHeight: 1080,
    fps: DEFAULT_FPS,
    bitrateMbps: 20,
    scale: 1.0,
    codec: 'auto',
    fullRange: true,
    bitDepth: 8,
    chromaSubsampling: '420',
    colorSpace: 'bt709',
    hdrMode: 'sdr',
    enableAbr: false,
    enableAdaptiveResolution: false,
    forceRelay: false,
    dynamicResize: true,
    useVdd: false,
    customScreenMode: -1,
    rendererMode: 'native',
    sharpness: 0.35,
    scaleMode: 'fit',
    videoFitMode: 'contain',
    packetsize: 0,
    jitterMode: 'ultra',
    hostAudio: false,
    muteAudio: false,
    audioBitrateKbps: 64,
    audioPacketDurationMs: 20,
    audioVbr: true,
    audioSilenceSuppression: true,
    volume: 100,
    muteOnFocusLoss: false,
    backgroundFpsMode: DEFAULT_BACKGROUND_FPS_MODE,
    backgroundFps: DEFAULT_BACKGROUND_FPS,
    keepAwake: false,
    autoReconnect: true,
    enableMic: false,
    mouseMode: 'desktop',
    cursorMode: CURSOR_MODE_REMOTE,
    hideLocalCursor: true,
    captureShortcuts: 'fullscreen',
    touchMode: isCoarsePointer ? 'ios' : 'direct',
    trackpadSensitivity: 1.5,
    keyboardLift: true,
    swapCtrlMeta: false,
    swapMouseButtons: false,
    reverseScroll: false,
    enableGamepad: true,
    swapGamepadButtons: false,
    enableClipboard: true,
    hudMode: isCoarsePointer ? 'collapsed' : 'expanded',
    portraitSplitLayout: false,
  };
}

export function normalizePlaySettings(saved, defaults = createDefaultPlayForm()) {
  const out = { ...defaults };
  if (!saved || typeof saved !== 'object') {
    return out;
  }

  if (['windowed', 'fullscreen'].includes(saved.displayMode)) out.displayMode = saved.displayMode;
  if (typeof saved.resolution === 'string') out.resolution = saved.resolution;
  if (typeof saved.customWidth === 'number' && saved.customWidth >= 640 && saved.customWidth <= 7680) {
    out.customWidth = saved.customWidth;
  }
  if (typeof saved.customHeight === 'number' && saved.customHeight >= 360 && saved.customHeight <= 4320) {
    out.customHeight = saved.customHeight;
  }
  if (
    typeof saved.fps === 'number' &&
    Number.isFinite(saved.fps) &&
    saved.fps >= FPS_MIN &&
    saved.fps <= FPS_MAX
  ) {
    out.fps = Math.round(saved.fps);
  }
  if (typeof saved.bitrateMbps === 'number' && saved.bitrateMbps >= BITRATE_MIN_MBPS && saved.bitrateMbps <= BITRATE_MAX_MBPS) {
    out.bitrateMbps = Math.round(saved.bitrateMbps);
  }
  if (typeof saved.scale === 'number' && saved.scale >= SCALE_MIN && saved.scale <= SCALE_MAX) {
    out.scale = saved.scale;
  }
  if (['auto', 'av1', 'hevc', 'h264'].includes(saved.codec)) out.codec = saved.codec;
  if (typeof saved.fullRange === 'boolean') out.fullRange = saved.fullRange;
  if (saved.bitDepth === 8 || saved.bitDepth === 10) out.bitDepth = saved.bitDepth;
  if (['420', '444'].includes(saved.chromaSubsampling)) out.chromaSubsampling = saved.chromaSubsampling;
  if (['bt709', 'p3', 'bt2020'].includes(saved.colorSpace)) out.colorSpace = saved.colorSpace;
  if (['sdr', 'pq', 'hlg'].includes(saved.hdrMode)) out.hdrMode = saved.hdrMode;
  if (typeof saved.enableAbr === 'boolean') out.enableAbr = saved.enableAbr;
  if (typeof saved.enableAdaptiveResolution === 'boolean') out.enableAdaptiveResolution = saved.enableAdaptiveResolution;
  if (typeof saved.forceRelay === 'boolean') out.forceRelay = saved.forceRelay;
  if (typeof saved.dynamicResize === 'boolean') out.dynamicResize = saved.dynamicResize;
  if (typeof saved.useVdd === 'boolean') out.useVdd = saved.useVdd;
  if (SCREEN_MODE_OPTIONS.includes(saved.customScreenMode)) out.customScreenMode = saved.customScreenMode;
  if (['webgl', 'native'].includes(saved.rendererMode)) out.rendererMode = saved.rendererMode;
  if (
    typeof saved.sharpness === 'number' &&
    Number.isFinite(saved.sharpness) &&
    saved.sharpness >= SHARPNESS_MIN &&
    saved.sharpness <= SHARPNESS_MAX
  ) {
    out.sharpness = Math.round(saved.sharpness * 20) / 20;
  }
  if (['fit', 'native'].includes(saved.scaleMode)) out.scaleMode = saved.scaleMode;
  if (VIDEO_FIT_MODES.includes(saved.videoFitMode)) out.videoFitMode = saved.videoFitMode;
  if (PACKETSIZE_OPTIONS.includes(saved.packetsize)) out.packetsize = saved.packetsize;
  if (['ultra', 'balanced', 'smooth'].includes(saved.jitterMode)) out.jitterMode = saved.jitterMode;
  if (typeof saved.hostAudio === 'boolean') out.hostAudio = saved.hostAudio;
  if (typeof saved.muteAudio === 'boolean') out.muteAudio = saved.muteAudio;
  if (AUDIO_BITRATE_OPTIONS.includes(saved.audioBitrateKbps)) out.audioBitrateKbps = saved.audioBitrateKbps;
  if (AUDIO_PTIME_OPTIONS.includes(saved.audioPacketDurationMs)) out.audioPacketDurationMs = saved.audioPacketDurationMs;
  if (typeof saved.audioVbr === 'boolean') out.audioVbr = saved.audioVbr;
  if (typeof saved.audioSilenceSuppression === 'boolean') out.audioSilenceSuppression = saved.audioSilenceSuppression;
  if (typeof saved.volume === 'number' && saved.volume >= 0 && saved.volume <= 100) out.volume = saved.volume;
  if (typeof saved.muteOnFocusLoss === 'boolean') out.muteOnFocusLoss = saved.muteOnFocusLoss;
  if (BACKGROUND_FPS_MODES.includes(saved.backgroundFpsMode)) out.backgroundFpsMode = saved.backgroundFpsMode;
  if (BACKGROUND_FPS_OPTIONS.includes(saved.backgroundFps)) out.backgroundFps = saved.backgroundFps;
  if (typeof saved.keepAwake === 'boolean') out.keepAwake = saved.keepAwake;
  if (typeof saved.autoReconnect === 'boolean') out.autoReconnect = saved.autoReconnect;
  if (typeof saved.enableMic === 'boolean') out.enableMic = saved.enableMic;
  if (['desktop', 'gaming'].includes(saved.mouseMode)) out.mouseMode = saved.mouseMode;
  out.cursorMode = normalizeCursorMode(saved.cursorMode, saved.hideLocalCursor);
  if (typeof saved.hideLocalCursor === 'boolean') out.hideLocalCursor = saved.hideLocalCursor;
  if (['never', 'fullscreen', 'always'].includes(saved.captureShortcuts)) out.captureShortcuts = saved.captureShortcuts;
  if (TOUCH_MODES.includes(saved.touchMode)) out.touchMode = saved.touchMode;
  if (
    typeof saved.trackpadSensitivity === 'number' &&
    saved.trackpadSensitivity >= TRACKPAD_SENS_MIN &&
    saved.trackpadSensitivity <= TRACKPAD_SENS_MAX
  ) {
    out.trackpadSensitivity = saved.trackpadSensitivity;
  }
  if (typeof saved.keyboardLift === 'boolean') out.keyboardLift = saved.keyboardLift;
  if (typeof saved.swapCtrlMeta === 'boolean') out.swapCtrlMeta = saved.swapCtrlMeta;
  if (typeof saved.swapMouseButtons === 'boolean') out.swapMouseButtons = saved.swapMouseButtons;
  if (typeof saved.reverseScroll === 'boolean') out.reverseScroll = saved.reverseScroll;
  if (typeof saved.enableGamepad === 'boolean') out.enableGamepad = saved.enableGamepad;
  if (typeof saved.swapGamepadButtons === 'boolean') out.swapGamepadButtons = saved.swapGamepadButtons;
  if (typeof saved.enableClipboard === 'boolean') out.enableClipboard = saved.enableClipboard;
  if (['expanded', 'collapsed', 'icon'].includes(saved.hudMode)) out.hudMode = saved.hudMode;
  if (typeof saved.portraitSplitLayout === 'boolean') out.portraitSplitLayout = saved.portraitSplitLayout;
  if (typeof saved.appid === 'number' && Number.isFinite(saved.appid)) out.appid = saved.appid;

  return out;
}

function resolveStorage(explicitStorage) {
  if (explicitStorage !== undefined) return explicitStorage;
  try {
    return typeof localStorage !== 'undefined' ? localStorage : null;
  } catch (_) {
    return null;
  }
}

/**
 * @param {{ storage?: Storage | null, isCoarsePointer?: boolean }} [options]
 */
export function loadPlaySettings({ storage = undefined, isCoarsePointer = false } = {}) {
  const defaults = createDefaultPlayForm({ isCoarsePointer });
  const store = resolveStorage(storage);
  if (!store) return defaults;
  try {
    const raw = store.getItem(PLAY_SETTINGS_STORAGE_KEY);
    if (!raw) return defaults;
    return normalizePlaySettings(JSON.parse(raw), defaults);
  } catch (_) {
    return defaults;
  }
}

/**
 * @param {Record<string, any>} form
 * @param {{ storage?: Storage | null }} [options]
 */
export function savePlaySettings(form, { storage = undefined } = {}) {
  const store = resolveStorage(storage);
  if (!store) return false;
  try {
    store.setItem(PLAY_SETTINGS_STORAGE_KEY, JSON.stringify({ ...form }));
    return true;
  } catch (_) {
    return false;
  }
}

function clamp01(value) {
  const n = Number(value);
  if (!Number.isFinite(n)) return 0;
  return Math.max(0, Math.min(1, n));
}

function normalizeSafeArea(safeArea) {
  if (!safeArea || typeof safeArea !== 'object') {
    return { top: 0, right: 0, bottom: 0, left: 0 };
  }
  const toPos = (v) => {
    const n = Number(v);
    return Number.isFinite(n) && n > 0 ? n : 0;
  };
  return {
    top: toPos(safeArea.top),
    right: toPos(safeArea.right),
    bottom: toPos(safeArea.bottom),
    left: toPos(safeArea.left),
  };
}

export function getViewportOrientation(viewportWidth, viewportHeight) {
  const w = Number(viewportWidth) || 0;
  const h = Number(viewportHeight) || 0;
  return h > w ? 'portrait' : 'landscape';
}

export function normalizeHudOrientationEntry(entry) {
  if (!entry || typeof entry !== 'object') return null;
  const rx = Number(entry.rx);
  const ry = Number(entry.ry);
  const custom = Boolean(entry.custom);
  if (!custom) {
    return { custom: false, rx: 0.5, ry: 0, dock: 'none' };
  }
  if (!Number.isFinite(rx) || !Number.isFinite(ry)) return null;
  const dock = HUD_DOCK_EDGES.includes(entry.dock) ? entry.dock : 'none';
  return {
    custom: true,
    rx: Number(clamp01(rx).toFixed(4)),
    ry: Number(clamp01(ry).toFixed(4)),
    dock,
  };
}

function normalizeHudOrientationsMap(rawOrientations) {
  const out = {};
  if (!rawOrientations || typeof rawOrientations !== 'object') return out;
  for (const ori of HUD_ORIENTATIONS) {
    const normalized = normalizeHudOrientationEntry(rawOrientations[ori]);
    if (normalized && normalized.custom) {
      out[ori] = normalized;
    }
  }
  return out;
}

const hudOrientationsCache = new WeakMap();

function cacheHudOrientations(store, orientations) {
  if (store && typeof store === 'object') {
    hudOrientationsCache.set(store, { ...orientations });
  }
}

/**
 * @param {{ storage?: Storage | null, orientation?: string }} [options]
 */
export function loadHudPosition({ storage = undefined, orientation = undefined } = {}) {
  const fallback = { custom: false, x: 0, y: 10 };
  const store = resolveStorage(storage);
  if (!store) return fallback;
  try {
    const raw = store.getItem(HUD_POS_STORAGE_KEY);
    if (!raw) {
      cacheHudOrientations(store, {});
      return fallback;
    }
    const saved = JSON.parse(raw);
    if (!saved || typeof saved !== 'object') {
      cacheHudOrientations(store, {});
      return fallback;
    }

    const hasFiniteXY =
      typeof saved.x === 'number' &&
      typeof saved.y === 'number' &&
      Number.isFinite(saved.x) &&
      Number.isFinite(saved.y);

    // Structured orientation-aware format (v2)
    if (saved.orientations && typeof saved.orientations === 'object') {
      const orientations = normalizeHudOrientationsMap(saved.orientations);
      cacheHudOrientations(store, orientations);
      const validOri = HUD_ORIENTATIONS.includes(orientation) ? orientation : null;
      const entry = validOri
        ? orientations[validOri]
        : orientations.landscape || orientations.portrait || null;

      if (entry && entry.custom) {
        return {
          custom: true,
          x: hasFiniteXY ? saved.x : 0,
          y: hasFiniteXY ? saved.y : 10,
          rx: entry.rx,
          ry: entry.ry,
          dock: entry.dock,
          orientations,
        };
      }
      if (validOri) {
        return {
          custom: false,
          x: 0,
          y: 10,
          rx: 0.5,
          ry: 0,
          dock: 'none',
          orientations,
        };
      }
      if (Object.keys(orientations).length === 0 && !hasFiniteXY) {
        return fallback;
      }
    }

    // One-time legacy v1 { x, y } load boundary
    cacheHudOrientations(store, {});
    if (hasFiniteXY) {
      return { custom: true, x: saved.x, y: saved.y };
    }
  } catch (_) {}
  return fallback;
}

/**
 * @param {Record<string, any>} pos
 * @param {{ storage?: Storage | null, orientation?: string }} [options]
 */
export function saveHudPosition(pos, { storage = undefined, orientation = undefined } = {}) {
  const store = resolveStorage(storage);
  if (!store) return false;
  try {
    const validOri = HUD_ORIENTATIONS.includes(orientation) ? orientation : null;
    const hasNormalizedFields =
      Boolean(pos?.orientations && typeof pos.orientations === 'object') ||
      (typeof pos?.rx === 'number' && Number.isFinite(pos.rx) && typeof pos?.ry === 'number' && Number.isFinite(pos.ry)) ||
      Boolean(validOri);

    const cachedOrientations =
      store && typeof store === 'object' ? hudOrientationsCache.get(store) || {} : {};

    if (!pos?.custom) {
      const baseOrientations =
        pos?.orientations && typeof pos.orientations === 'object'
          ? normalizeHudOrientationsMap(pos.orientations)
          : { ...cachedOrientations };
      if (validOri && Object.keys(baseOrientations).length > 0) {
        const nextOrientations = { ...baseOrientations };
        delete nextOrientations[validOri];
        cacheHudOrientations(store, nextOrientations);
        if (Object.keys(nextOrientations).length === 0) {
          store.removeItem(HUD_POS_STORAGE_KEY);
          return true;
        }
        store.setItem(
          HUD_POS_STORAGE_KEY,
          JSON.stringify({
            version: 2,
            x: Math.round(Number(pos.x) || 0),
            y: Math.round(Number(pos.y) || 10),
            orientations: nextOrientations,
          })
        );
        return true;
      }
      cacheHudOrientations(store, {});
      store.removeItem(HUD_POS_STORAGE_KEY);
      return true;
    }

    if (!hasNormalizedFields) {
      cacheHudOrientations(store, {});
      store.setItem(HUD_POS_STORAGE_KEY, JSON.stringify({ x: Math.round(pos.x), y: Math.round(pos.y) }));
      return true;
    }

    const nextOrientations = {
      ...cachedOrientations,
      ...normalizeHudOrientationsMap(pos.orientations),
    };

    if (validOri && Number.isFinite(Number(pos.rx)) && Number.isFinite(Number(pos.ry))) {
      const normalized = normalizeHudOrientationEntry({
        custom: true,
        rx: pos.rx,
        ry: pos.ry,
        dock: pos.dock,
      });
      if (normalized) {
        nextOrientations[validOri] = normalized;
      }
    }

    cacheHudOrientations(store, nextOrientations);
    const payload = {
      version: 2,
      x: Math.round(Number(pos.x) || 0),
      y: Math.round(Number(pos.y) || 10),
      orientations: nextOrientations,
    };
    store.setItem(HUD_POS_STORAGE_KEY, JSON.stringify(payload));
    return true;
  } catch (_) {
    return false;
  }
}

export function clampHudRectPosition({
  x,
  y,
  width,
  height,
  viewportWidth,
  viewportHeight,
  pad = 6,
  safeArea = null,
}) {
  const sa = normalizeSafeArea(safeArea);
  const minX = pad + sa.left;
  const minY = pad + sa.top;
  const maxX = Math.max(minX, viewportWidth - sa.right - width - pad);
  const maxY = Math.max(minY, viewportHeight - sa.bottom - height - pad);
  return {
    x: Math.round(Math.max(minX, Math.min(maxX, x))),
    y: Math.round(Math.max(minY, Math.min(maxY, y))),
  };
}

export function computeNormalizedHudPosition({
  x,
  y,
  width,
  height,
  viewportWidth,
  viewportHeight,
  safeArea = null,
  pad = 6,
  allowEdgeDock = false,
  edgeSnapThreshold = 22,
  dockEdges = ['left', 'right', 'top'],
}) {
  const sa = normalizeSafeArea(safeArea);
  const minX = pad + sa.left;
  const minY = pad + sa.top;
  const maxX = Math.max(minX, viewportWidth - sa.right - width - pad);
  const maxY = Math.max(minY, viewportHeight - sa.bottom - height - pad);

  let clampedX = Math.round(Math.max(minX, Math.min(maxX, x)));
  let clampedY = Math.round(Math.max(minY, Math.min(maxY, y)));
  let dock = 'none';

  if (allowEdgeDock && edgeSnapThreshold > 0) {
    const candidates = [];
    if (dockEdges.includes('left')) {
      const distLeft = Math.max(0, clampedX - minX);
      if (distLeft <= edgeSnapThreshold) candidates.push({ edge: 'left', dist: distLeft });
    }
    if (dockEdges.includes('right')) {
      const distRight = Math.max(0, maxX - clampedX);
      if (distRight <= edgeSnapThreshold) candidates.push({ edge: 'right', dist: distRight });
    }
    if (dockEdges.includes('top')) {
      const distTop = Math.max(0, clampedY - minY);
      if (distTop <= edgeSnapThreshold) candidates.push({ edge: 'top', dist: distTop });
    }
    if (dockEdges.includes('bottom')) {
      const distBottom = Math.max(0, maxY - clampedY);
      if (distBottom <= edgeSnapThreshold) candidates.push({ edge: 'bottom', dist: distBottom });
    }
    if (candidates.length > 0) {
      candidates.sort((a, b) => a.dist - b.dist);
      dock = candidates[0].edge;
    }
  }

  const spanX = maxX - minX;
  const spanY = maxY - minY;
  let rx = spanX > 0 ? clamp01((clampedX - minX) / spanX) : 0.5;
  let ry = spanY > 0 ? clamp01((clampedY - minY) / spanY) : 0;

  if (dock === 'left') {
    rx = 0;
    clampedX = Math.round(sa.left);
  } else if (dock === 'right') {
    rx = 1;
    clampedX = Math.round(Math.max(sa.left, viewportWidth - sa.right - width));
  } else if (dock === 'top') {
    ry = 0;
    clampedY = Math.round(sa.top);
  } else if (dock === 'bottom') {
    ry = 1;
    clampedY = Math.round(Math.max(sa.top, viewportHeight - sa.bottom - height));
  }

  return {
    custom: true,
    x: clampedX,
    y: clampedY,
    rx: Number(rx.toFixed(4)),
    ry: Number(ry.toFixed(4)),
    dock,
  };
}

export function resolveHudPixelPosition(
  hudPos,
  {
    viewportWidth,
    viewportHeight,
    width = 0,
    height = 0,
    safeArea = null,
    pad = 6,
    orientation,
    applyEdgeDock = false,
  }
) {
  const sa = normalizeSafeArea(safeArea);
  const ori = HUD_ORIENTATIONS.includes(orientation)
    ? orientation
    : getViewportOrientation(viewportWidth, viewportHeight);
  const minX = pad + sa.left;
  const minY = pad + sa.top;
  const maxX = Math.max(minX, viewportWidth - sa.right - width - pad);
  const maxY = Math.max(minY, viewportHeight - sa.bottom - height - pad);

  const oriEntry = hudPos?.orientations?.[ori];
  const normalizedEntry =
    oriEntry && oriEntry.custom
      ? normalizeHudOrientationEntry(oriEntry)
      : !hudPos?.orientations &&
          hudPos?.custom &&
          typeof hudPos.rx === 'number' &&
          Number.isFinite(hudPos.rx) &&
          typeof hudPos.ry === 'number' &&
          Number.isFinite(hudPos.ry)
        ? normalizeHudOrientationEntry(hudPos)
        : null;

  if (normalizedEntry && normalizedEntry.custom) {
    const dock = normalizedEntry.dock;
    const spanX = maxX - minX;
    const spanY = maxY - minY;
    let x = Math.round(minX + normalizedEntry.rx * spanX);
    let y = Math.round(minY + normalizedEntry.ry * spanY);

    if (applyEdgeDock) {
      if (dock === 'left') x = Math.round(sa.left);
      else if (dock === 'right') x = Math.round(Math.max(sa.left, viewportWidth - sa.right - width));
      else if (dock === 'top') y = Math.round(sa.top);
      else if (dock === 'bottom') y = Math.round(Math.max(sa.top, viewportHeight - sa.bottom - height));
    }

    return {
      custom: true,
      x,
      y,
      rx: normalizedEntry.rx,
      ry: normalizedEntry.ry,
      dock,
      orientation: ori,
    };
  }

  // Legacy fallback when no orientation map exists
  if (!hudPos?.orientations && hudPos?.custom && Number.isFinite(Number(hudPos.x)) && Number.isFinite(Number(hudPos.y))) {
    const clamped = clampHudRectPosition({
      x: Number(hudPos.x),
      y: Number(hudPos.y),
      width,
      height,
      viewportWidth,
      viewportHeight,
      pad,
      safeArea: sa,
    });
    return {
      custom: true,
      x: clamped.x,
      y: clamped.y,
      rx: maxX > minX ? Number(clamp01((clamped.x - minX) / (maxX - minX)).toFixed(4)) : 0.5,
      ry: maxY > minY ? Number(clamp01((clamped.y - minY) / (maxY - minY)).toFixed(4)) : 0,
      dock: 'none',
      orientation: ori,
    };
  }

  return {
    custom: false,
    x: Math.round(Math.max(minX, (viewportWidth - width) / 2)),
    y: Math.round(Math.max(minY, 10 + sa.top)),
    rx: 0.5,
    ry: 0,
    dock: 'none',
    orientation: ori,
  };
}

/**
 * @param {Record<string, any> | null | undefined} hudPos
 * @param {{ enabled?: boolean, orientation?: string }} [options]
 */
export function resolveHudAutoHideEdge(hudPos, { enabled = false, orientation = undefined } = {}) {
  if (!enabled) return 'none';
  if (!hudPos || typeof hudPos !== 'object') return 'top';

  const hasOriMap = Boolean(hudPos.orientations && typeof hudPos.orientations === 'object');
  const validOri = HUD_ORIENTATIONS.includes(orientation) ? orientation : null;
  const oriEntry = hasOriMap && validOri ? hudPos.orientations[validOri] : null;

  if (hasOriMap && validOri) {
    if (!oriEntry || !oriEntry.custom) return 'top';
    const dock = oriEntry.dock || 'none';
    return ['top', 'bottom', 'left', 'right'].includes(dock) ? dock : 'none';
  }

  if (!hudPos.custom) return 'top';
  const dock = hudPos.dock || 'none';
  return ['top', 'bottom', 'left', 'right'].includes(dock) ? dock : 'none';
}

export function snapHudPositionToNearestEdge({
  x,
  y,
  width,
  height,
  viewportWidth,
  viewportHeight,
  safeArea = null,
  pad = 6,
  dockEdges = ['top', 'left', 'right', 'bottom'],
}) {
  const sa = normalizeSafeArea(safeArea);
  const minX = pad + sa.left;
  const minY = pad + sa.top;
  const maxX = Math.max(minX, viewportWidth - sa.right - width - pad);
  const maxY = Math.max(minY, viewportHeight - sa.bottom - height - pad);

  const clampedX = Math.round(Math.max(minX, Math.min(maxX, x)));
  const clampedY = Math.round(Math.max(minY, Math.min(maxY, y)));

  const edges = Array.isArray(dockEdges) && dockEdges.length > 0 ? dockEdges : ['top', 'left', 'right', 'bottom'];
  const distances = {
    top: Math.max(0, clampedY - minY),
    bottom: Math.max(0, maxY - clampedY),
    left: Math.max(0, clampedX - minX),
    right: Math.max(0, maxX - clampedX),
  };

  let nearest = edges[0];
  let bestDist = Infinity;
  for (const edge of edges) {
    if (!Object.prototype.hasOwnProperty.call(distances, edge)) continue;
    const d = distances[edge];
    if (d < bestDist) {
      bestDist = d;
      nearest = edge;
    }
  }

  return computeNormalizedHudPosition({
    x: clampedX,
    y: clampedY,
    width,
    height,
    viewportWidth,
    viewportHeight,
    safeArea: sa,
    pad,
    allowEdgeDock: true,
    edgeSnapThreshold: Math.max(viewportWidth, viewportHeight, 1) + 1000,
    dockEdges: [nearest],
  });
}

// Older clients stored a list position. Hosts that supply IDs can now reorder apps freely.
export function selectedAppId(apps, selection) {
  const app = apps.find((a) => a.id === selection) ?? apps.find((a) => a.index === selection);
  if (app) return app.id ?? app.index;
  // A deleted ID must not silently launch another application. Index-only hosts
  // have no stable identity to restore, so keep their original default selection.
  return apps[0]?.id == null ? apps[0]?.index ?? selection : selection;
}

/**
 * Purely derive effective stream options from persisted user preferences + current host capabilities.
 * Never mutates the persisted `form` object so temporary host constraints never overwrite localStorage.
 */
/**
 * @param {Record<string, any>} form
 * @param {Record<string, any> | null | undefined} serverConfig
 * @param {{ hasTurnRelay?: boolean }} [options]
 */
export function deriveEffectivePlayOptions(form, serverConfig, { hasTurnRelay = undefined } = {}) {
  if (!form || typeof form !== 'object') return {};
  const effective = { ...form };
  if (!serverConfig || typeof serverConfig !== 'object') {
    if (hasTurnRelay !== undefined && !hasTurnRelay) {
      effective.forceRelay = false;
    }
    return effective;
  }

  if (!serverConfig.micEnabled) effective.enableMic = false;
  if (!serverConfig.clipboardEnabled) effective.enableClipboard = false;
  const relayAvailable =
    hasTurnRelay !== undefined ? Boolean(hasTurnRelay) : Boolean(serverConfig.hasTurnRelay);
  if (!relayAvailable) effective.forceRelay = false;
  if (
    effective.codec !== 'auto' &&
    Array.isArray(serverConfig.codecs) &&
    !serverConfig.codecs.includes(effective.codec)
  ) {
    effective.codec = 'auto';
  }
  if (Array.isArray(serverConfig.apps) && serverConfig.apps.length > 0) {
    effective.appid = selectedAppId(serverConfig.apps, form.appid);
  }
  return effective;
}

export function sanitizeStreamResolution(width, height) {
  const rawW = Number(width);
  const rawH = Number(height);
  if (!Number.isFinite(rawW) || !Number.isFinite(rawH) || rawW <= 0 || rawH <= 0) {
    return null;
  }
  const w = Math.max(RESOLUTION_MIN_WIDTH, Math.min(RESOLUTION_MAX_WIDTH, Math.round(rawW))) & ~1;
  const h = Math.max(RESOLUTION_MIN_HEIGHT, Math.min(RESOLUTION_MAX_HEIGHT, Math.round(rawH))) & ~1;
  return { width: w, height: h };
}

export function computeWindowResolution(
  width,
  height,
  dpr = 1.0,
  {
    portraitSplit = false,
    topInsetPx = PORTRAIT_SPLIT_TOP_OFFSET_PX,
    splitHeightRatio = PORTRAIT_SPLIT_HEIGHT_RATIO,
  } = {}
) {
  const ratio = Number(dpr) || 1.0;
  const cssW = Number(width) || 1920;
  const rawCssH = Number(height) || 1080;
  let cssH = rawCssH;
  const isSplitPortrait = Boolean(portraitSplit) && cssW < rawCssH;
  if (isSplitPortrait) {
    const safeTopInset = Number.isFinite(Number(topInsetPx))
      ? Math.max(0, Number(topInsetPx))
      : PORTRAIT_SPLIT_TOP_OFFSET_PX;
    const heightRatio =
      Number.isFinite(Number(splitHeightRatio)) && Number(splitHeightRatio) > 0
        ? Math.min(1, Number(splitHeightRatio))
        : PORTRAIT_SPLIT_HEIGHT_RATIO;
    const usableH = Math.max(180, rawCssH - safeTopInset);
    cssH = Math.max(180, usableH * heightRatio);
  }
  let physW = cssW * ratio;
  let physH = cssH * ratio;
  if (isSplitPortrait && physW > 0 && physH > 0) {
    const minScale = Math.max(RESOLUTION_MIN_WIDTH / physW, RESOLUTION_MIN_HEIGHT / physH);
    if (minScale > 1) {
      physW *= minScale;
      physH *= minScale;
    }
    const maxScale = Math.min(RESOLUTION_MAX_WIDTH / physW, RESOLUTION_MAX_HEIGHT / physH);
    if (maxScale < 1) {
      physW *= maxScale;
      physH *= maxScale;
    }
  }
  const rawW = isSplitPortrait ? Math.round(physW) : Math.floor(physW + 1e-3);
  const rawH = isSplitPortrait ? Math.round(physH) : Math.floor(physH + 1e-3);
  const w = Math.max(RESOLUTION_MIN_WIDTH, Math.min(RESOLUTION_MAX_WIDTH, rawW)) & ~1;
  const h = Math.max(RESOLUTION_MIN_HEIGHT, Math.min(RESOLUTION_MAX_HEIGHT, rawH)) & ~1;
  return { width: w, height: h };
}

export const AUTO_PIXEL_SNAP_MAX_DELTA_PX = 12;

/**
 * Compute CSS style for <video> that guarantees bit-exact 1:1 physical-pixel
 * presentation (with integer physical-pixel centering offsets to avoid 0.5px
 * subpixel blur) whenever:
 *  - scaleMode === 'native' (explicit 1:1) and the stream fits inside the stage, OR
 *  - scaleMode === 'fit' with videoFitMode === 'contain' and the stream is already
 *    within AUTO_PIXEL_SNAP_MAX_DELTA_PX physical pixels of the fitted size (e.g.
 *    odd viewport dimensions rounded down to even, fractional DPR, or minor chrome drift).
 */
export function computeVideoPresentationStyle({
  scaleMode = 'fit',
  videoFitMode = 'contain',
  videoWidth = 0,
  videoHeight = 0,
  viewportWidth = 0,
  viewportHeight = 0,
  dpr = 1,
  portraitSplit = false,
} = {}) {
  const vw = Number(videoWidth) || 0;
  const vh = Number(videoHeight) || 0;
  const ratio = Number.isFinite(Number(dpr)) && Number(dpr) > 0 ? Number(dpr) : 1;
  const vpW = Number(viewportWidth) || 0;
  const vpH = Number(viewportHeight) || 0;
  const physVpW = vpW > 0 ? Math.floor(vpW * ratio + 1e-3) : 0;
  const physVpH = vpH > 0 ? Math.floor(vpH * ratio + 1e-3) : 0;

  if (scaleMode === 'native') {
    if (!vw || !vh) return {};
    const cssW = vw / ratio;
    const cssH = vh / ratio;
    if (portraitSplit) {
      return {
        width: `${cssW}px`,
        height: cssW > vpW ? 'auto' : `${cssH}px`,
        maxWidth: '100%',
        maxHeight: '58%',
      };
    }
    if (physVpW > 0 && physVpH > 0 && vw <= physVpW && vh <= physVpH) {
      const leftPhys = Math.floor((physVpW - vw) / 2);
      const topPhys = Math.floor((physVpH - vh) / 2);
      return {
        position: 'absolute',
        left: `${leftPhys / ratio}px`,
        top: `${topPhys / ratio}px`,
        width: `${cssW}px`,
        height: `${cssH}px`,
        objectFit: 'contain',
      };
    }
    return {
      width: `${cssW}px`,
      height: `${cssH}px`,
      maxWidth: '100%',
      maxHeight: '100%',
      objectFit: 'contain',
    };
  }

  const fit = videoFitMode || 'contain';
  if (
    fit === 'contain' &&
    !portraitSplit &&
    vw > 0 &&
    vh > 0 &&
    physVpW > 0 &&
    physVpH > 0 &&
    vw <= physVpW &&
    vh <= physVpH
  ) {
    const containScale = Math.min(physVpW / vw, physVpH / vh);
    const containW = vw * containScale;
    const containH = vh * containScale;
    if (
      containW - vw <= AUTO_PIXEL_SNAP_MAX_DELTA_PX + 1e-3 &&
      containH - vh <= AUTO_PIXEL_SNAP_MAX_DELTA_PX + 1e-3
    ) {
      const leftPhys = Math.floor((physVpW - vw) / 2);
      const topPhys = Math.floor((physVpH - vh) / 2);
      return {
        position: 'absolute',
        left: `${leftPhys / ratio}px`,
        top: `${topPhys / ratio}px`,
        width: `${vw / ratio}px`,
        height: `${vh / ratio}px`,
        objectFit: 'contain',
      };
    }
  }

  return {
    objectFit: fit,
  };
}

export function buildStreamingViewportContent(baseContent) {
  const tokens = String(baseContent || 'width=device-width, initial-scale=1.0, viewport-fit=cover')
    .split(',')
    .map((part) => part.trim())
    .filter(Boolean)
    .filter(
      (part) =>
        !/^maximum-scale\s*=/i.test(part) &&
        !/^user-scalable\s*=/i.test(part) &&
        !/^viewport-fit\s*=/i.test(part)
    );
  if (!tokens.some((part) => /^width\s*=/i.test(part))) {
    tokens.unshift('width=device-width');
  }
  if (!tokens.some((part) => /^initial-scale\s*=/i.test(part))) {
    tokens.push('initial-scale=1.0');
  }
  tokens.push('viewport-fit=cover', 'maximum-scale=1.0', 'user-scalable=no');
  return tokens.join(', ');
}

export function resolveStreamDimensions(form, windowResolution, activeResolution = null) {
  const activeW = Math.round(Number(activeResolution?.width) || 0) & ~1;
  const activeH = Math.round(Number(activeResolution?.height) || 0) & ~1;
  if (activeW >= 320 && activeH >= 240) {
    return {
      width: activeW,
      height: activeH,
      lockedToActive: true,
    };
  }
  if (form.resolution === 'window') {
    return {
      width: windowResolution?.width || 1920,
      height: windowResolution?.height || 1080,
    };
  }
  if (form.resolution === 'custom') {
    return sanitizeStreamResolution(form.customWidth || 1920, form.customHeight || 1080) || { width: 1920, height: 1080 };
  }
  const [w, h] = String(form.resolution || '').split('x').map((n) => parseInt(n, 10));
  return { width: w || 1920, height: h || 1080 };
}

export function computeLogicalResolution(width, height, scale) {
  const s = Number(scale) || 1.0;
  const w = Number(width) || 0;
  const h = Number(height) || 0;
  if (w <= 0 || h <= 0) return { width: 0, height: 0 };
  const lw = Math.max(320, Math.round(w / s)) & ~1;
  const lh = Math.max(240, Math.round((lw * h) / Math.max(1, w))) & ~1;
  return { width: lw, height: lh };
}

export function mapHudModeToHudState(hudMode) {
  if (hudMode === 'icon') return 'icon';
  if (hudMode === 'collapsed') return 'compact';
  return 'expanded';
}

export function buildConnectOptions(form, serverConfig, { width, height, iceServers, hasTurnRelay }) {
  const effective = deriveEffectivePlayOptions(form, serverConfig, { hasTurnRelay });
  const { minBitrateMbps, maxBitrateMbps, maxFps } = resolveHostStreamLimits(serverConfig);
  const bitrateMbps = Math.max(
    minBitrateMbps,
    Math.min(maxBitrateMbps, Math.round(Number(effective.bitrateMbps) || 20))
  );
  const fps = clampStreamFps(effective.fps, DEFAULT_FPS, maxFps);
  const caps = serverConfig?.capabilities || {};
  return {
    bitrateMbps,
    options: {
      width,
      height,
      fps,
      bitrateKbps: bitrateMbps * 1000,
      scale: caps.hidpiScale ? effective.scale : 1.0,
      codec: effective.codec,
      appid: effective.appid,
      useVdd: caps.virtualDisplay ? Boolean(effective.useVdd) : false,
      customScreenMode: caps.virtualDisplay ? effective.customScreenMode : -1,
      enableMic: Boolean(effective.enableMic && serverConfig?.micEnabled),
      enableClipboard: Boolean(effective.enableClipboard && serverConfig?.clipboardEnabled),
      hostAudio: Boolean(effective.hostAudio),
      muteAudio: Boolean(effective.muteAudio),
      audioBitrateKbps: effective.audioBitrateKbps,
      audioPacketDurationMs: effective.audioPacketDurationMs,
      audioVbr: Boolean(effective.audioVbr),
      audioSilenceSuppression: Boolean(effective.audioSilenceSuppression),
      fullRange: Boolean(effective.fullRange),
      bitDepth: Number(effective.bitDepth) === 10 ? 10 : 8,
      chromaSubsampling: effective.chromaSubsampling === '444' ? '444' : '420',
      colorSpace: ['p3', 'bt2020'].includes(effective.colorSpace) ? effective.colorSpace : 'bt709',
      hdrMode: ['pq', 'hlg'].includes(effective.hdrMode) ? effective.hdrMode : 'sdr',
      enableAbr: Boolean(effective.enableAbr),
      enableAdaptiveResolution: Boolean(caps.adaptiveResolution && effective.enableAdaptiveResolution),
      forceRelay: Boolean(effective.forceRelay && hasTurnRelay),
      iceServers: Array.isArray(iceServers) ? iceServers : [],
      packetsize: effective.packetsize,
      jitterMode: effective.jitterMode,
    },
  };
}

export function createInitialStats() {
  return {
    fps: 0,
    bitrateMbps: 0,
    rttMs: 0,
    decodeMs: 0,
    lossPct: 0,
    jitterMs: 0,
    jitterBufferMs: 0,
    framesDropped: 0,
    nackCount: 0,
    pliCount: 0,
    freezeCount: 0,
    idleFreezeCount: 0,
    videoWidth: 0,
    videoHeight: 0,
    renderWidth: 0,
    renderHeight: 0,
    iceRoute: '',
    localCandidateType: '',
    remoteCandidateType: '',
    iceProtocol: '',
  };
}

export function resetStats(stats, { keepIceRoute = true } = {}) {
  stats.fps = 0;
  stats.bitrateMbps = 0;
  stats.rttMs = 0;
  stats.decodeMs = 0;
  stats.lossPct = 0;
  stats.jitterMs = 0;
  stats.jitterBufferMs = 0;
  stats.framesDropped = 0;
  stats.nackCount = 0;
  stats.pliCount = 0;
  stats.freezeCount = 0;
  stats.idleFreezeCount = 0;
  stats.videoWidth = 0;
  stats.videoHeight = 0;
  stats.renderWidth = 0;
  stats.renderHeight = 0;
  if (!keepIceRoute) {
    stats.iceRoute = '';
    stats.localCandidateType = '';
    stats.remoteCandidateType = '';
    stats.iceProtocol = '';
  }
}

export function applySessionStats(stats, sample) {
  if (!sample) return;
  stats.fps = sample.fps;
  stats.bitrateMbps = sample.bitrateMbps || 0;
  stats.rttMs = sample.rttMs;
  stats.decodeMs = sample.decodeMs;
  stats.lossPct = sample.lossPct;
  stats.jitterMs = sample.jitterMs;
  stats.jitterBufferMs = sample.jitterBufferMs || 0;
  stats.framesDropped = sample.framesDropped || 0;
  stats.nackCount = sample.nackCount || 0;
  stats.pliCount = sample.pliCount || 0;
  stats.freezeCount = sample.freezeCount || 0;
  stats.idleFreezeCount = sample.idleFreezeCount || 0;
  stats.videoWidth = sample.videoWidth || 0;
  stats.videoHeight = sample.videoHeight || 0;
  stats.renderWidth = sample.renderWidth || 0;
  stats.renderHeight = sample.renderHeight || 0;
  stats.iceRoute = sample.iceRoute || '';
  stats.localCandidateType = sample.localCandidateType || '';
  stats.remoteCandidateType = sample.remoteCandidateType || '';
  stats.iceProtocol = sample.iceProtocol || '';
}

export function clampViewportPan({ scale, panX, panY, viewportWidth, viewportHeight }) {
  const w = viewportWidth || 1;
  const h = viewportHeight || 1;
  const maxX = Math.max(0, (w * (scale - 1)) / 2);
  const maxY = Math.max(0, (h * (scale - 1)) / 2);
  return {
    panX: Math.max(-maxX, Math.min(maxX, panX)),
    panY: Math.max(-maxY, Math.min(maxY, panY)),
  };
}

/**
 * @param {{
 *   viewport: { scale: number, panX: number, panY: number },
 *   gesture?: { scaleFactor?: number, panDx?: number, panDy?: number, cx?: number, cy?: number },
 *   viewportWidth: number,
 *   viewportHeight: number,
 * }} params
 */
export function computeViewportGesture({ viewport, gesture = {}, viewportWidth, viewportHeight }) {
  const { scaleFactor = 1, panDx = 0, panDy = 0, cx = 0, cy = 0 } = gesture;
  const prevScale = viewport.scale;
  const nextScale = Math.max(1.0, Math.min(4.0, prevScale * scaleFactor));
  if (nextScale <= 1.02) {
    return { scale: 1, panX: 0, panY: 0 };
  }
  const centerX = (viewportWidth || 1) / 2;
  const centerY = (viewportHeight || 1) / 2;
  const ratio = nextScale / prevScale;
  const relX = cx - centerX;
  const relY = cy - centerY;
  const rawPanX = relX - (relX - viewport.panX) * ratio + panDx;
  const rawPanY = relY - (relY - viewport.panY) * ratio + panDy;
  const clamped = clampViewportPan({
    scale: nextScale,
    panX: rawPanX,
    panY: rawPanY,
    viewportWidth,
    viewportHeight,
  });
  return {
    scale: nextScale,
    panX: clamped.panX,
    panY: clamped.panY,
  };
}

export function computeKeyboardLift({
  softKeyboardOpen,
  isStreaming,
  keyboardLiftEnabled,
  portraitSplitActive = false,
  layoutHeight,
  visualViewportHeight,
  visualViewportTop = 0,
  baselineHeight,
  anchorY,
  allowFallback = false,
}) {
  if (!softKeyboardOpen || !isStreaming || portraitSplitActive) {
    return { liftY: 0, needsFallbackTimer: false };
  }
  const hasVv = Number.isFinite(visualViewportHeight) && visualViewportHeight > 0;
  const vvH = hasVv ? visualViewportHeight : layoutHeight;
  const vvTop = hasVv ? Number(visualViewportTop) || 0 : 0;
  const fullH = Math.max(baselineHeight || 0, layoutHeight || 0, vvH + vvTop);
  const measuredKb = Math.max(0, fullH - (vvH + vvTop));

  if (!keyboardLiftEnabled) {
    return { liftY: 0, needsFallbackTimer: false };
  }

  let effectiveKbH = measuredKb;
  if (effectiveKbH < 80) {
    if (!allowFallback) {
      return { liftY: null, needsFallbackTimer: true };
    }
    effectiveKbH = Math.round(fullH * 0.36);
  }

  const visibleBottom = hasVv && measuredKb >= 80 ? Math.round(vvTop + vvH) : Math.max(80, fullH - effectiveKbH);
  const safeBottom = Math.max(80, visibleBottom - 10);
  const resolvedAnchorY = Number.isFinite(anchorY) ? anchorY : Math.round(fullH * 0.5);

  if (resolvedAnchorY > safeBottom) {
    const needed = resolvedAnchorY - safeBottom;
    const maxLift = Math.max(0, effectiveKbH);
    return { liftY: -Math.min(needed, maxLift), needsFallbackTimer: false };
  }
  return { liftY: 0, needsFallbackTimer: false };
}

const SCENE_PRESET_KEYS = [
  'resolution',
  'customWidth',
  'customHeight',
  'fps',
  'bitrateMbps',
  'scale',
  'codec',
  'fullRange',
  'bitDepth',
  'chromaSubsampling',
  'colorSpace',
  'hdrMode',
  'jitterMode',
  'enableAbr',
  'enableAdaptiveResolution',
  'videoFitMode',
  'rendererMode',
];

export function normalizeCustomScenePresets(raw) {
  if (!Array.isArray(raw)) return [];
  const defaults = createDefaultPlayForm();
  const seen = new Set();
  const out = [];
  for (const item of raw) {
    if (!item || typeof item !== 'object') continue;
    const id = String(item.id || '').trim();
    const name = String(item.name || '').trim().slice(0, 32);
    if (!id || !name || seen.has(id)) continue;
    seen.add(id);
    const normalized = normalizePlaySettings(item.patch || {}, defaults);
    const patch = {};
    for (const k of SCENE_PRESET_KEYS) {
      if (item.patch && Object.prototype.hasOwnProperty.call(item.patch, k)) {
        patch[k] = normalized[k];
      }
    }
    out.push({ id, name, builtin: false, patch });
    if (out.length >= 16) break;
  }
  return out;
}

/**
 * @param {{ storage?: Storage | null }} [options]
 */
export function loadCustomScenePresets({ storage = undefined } = {}) {
  const store = resolveStorage(storage);
  if (!store) return [];
  try {
    const raw = store.getItem(PLAY_SCENE_PRESETS_STORAGE_KEY);
    if (!raw) return [];
    return normalizeCustomScenePresets(JSON.parse(raw));
  } catch (_) {
    return [];
  }
}

/**
 * @param {any[]} presets
 * @param {{ storage?: Storage | null }} [options]
 */
export function saveCustomScenePresets(presets, { storage = undefined } = {}) {
  const store = resolveStorage(storage);
  if (!store) return false;
  try {
    store.setItem(PLAY_SCENE_PRESETS_STORAGE_KEY, JSON.stringify(normalizeCustomScenePresets(presets)));
    return true;
  } catch (_) {
    return false;
  }
}

export function createScenePresetFromForm(name, form) {
  const cleanName = String(name || '').trim().slice(0, 32);
  if (!cleanName) return null;
  const normalized = normalizePlaySettings(form);
  const patch = {};
  for (const k of SCENE_PRESET_KEYS) {
    patch[k] = normalized[k];
  }
  return {
    id: `custom_${Date.now().toString(36)}_${Math.random().toString(36).slice(2, 6)}`,
    name: cleanName,
    builtin: false,
    patch,
  };
}

export function applyScenePresetToForm(form, preset, availableCodecs = null) {
  if (!form || !preset?.patch) return form;
  const merged = normalizePlaySettings({ ...form, ...preset.patch }, form);
  for (const k of SCENE_PRESET_KEYS) {
    if (Object.prototype.hasOwnProperty.call(preset.patch, k)) {
      form[k] = merged[k];
    }
  }
  if (Array.isArray(availableCodecs) && form.codec !== 'auto' && !availableCodecs.includes(form.codec)) {
    form.codec = 'auto';
  }
  return form;
}

export function deleteCustomScenePreset(presets, id) {
  return (Array.isArray(presets) ? presets : []).filter((p) => p && p.id !== id);
}

/**
 * @param {{ form?: Record<string, any>, customPresets?: any[], hudConfig?: any, customButtons?: any }} [params]
 */
export function exportFullPlayBackup({ form = undefined, customPresets = [], hudConfig = null, customButtons = null } = {}) {
  return {
    schema: PLAY_BACKUP_SCHEMA,
    version: 1,
    exportedAt: new Date().toISOString(),
    settings: normalizePlaySettings(form),
    scenePresets: normalizeCustomScenePresets(customPresets),
    hudConfig: hudConfig && typeof hudConfig === 'object' ? JSON.parse(JSON.stringify(hudConfig)) : null,
    customButtons: customButtons && typeof customButtons === 'object' ? JSON.parse(JSON.stringify(customButtons)) : null,
  };
}

export function parseFullPlayBackup(rawInput) {
  let obj = rawInput;
  if (typeof rawInput === 'string') {
    try {
      obj = JSON.parse(rawInput);
    } catch (_) {
      return { ok: false, error: 'invalid_json', data: null };
    }
  }
  if (!obj || typeof obj !== 'object' || obj.schema !== PLAY_BACKUP_SCHEMA) {
    return { ok: false, error: 'invalid_schema', data: null };
  }
  return {
    ok: true,
    error: null,
    data: {
      settings: obj.settings && typeof obj.settings === 'object' ? normalizePlaySettings(obj.settings) : null,
      scenePresets: Array.isArray(obj.scenePresets) ? normalizeCustomScenePresets(obj.scenePresets) : null,
      hudConfig: obj.hudConfig && typeof obj.hudConfig === 'object' ? obj.hudConfig : null,
      customButtons: obj.customButtons && typeof obj.customButtons === 'object' ? obj.customButtons : null,
    },
  };
}
