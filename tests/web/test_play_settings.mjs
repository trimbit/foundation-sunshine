import assert from 'node:assert/strict';
import test from 'node:test';
import {
  BITRATE_MAX_MBPS,
  BUILTIN_SCENE_PRESETS,
  FPS_MAX,
  FPS_MIN,
  HIDPI_SCALE_OPTIONS,
  HUD_DOCK_EDGES,
  HUD_POS_STORAGE_KEY,
  PLAY_SCENE_PRESETS_STORAGE_KEY,
  PLAY_SETTINGS_STORAGE_KEY,
  SCALE_MAX,
  SCALE_MIN,
  SHARPNESS_MAX,
  SHARPNESS_MIN,
  TOUCH_MODES,
  TRACKPAD_SENS_MAX,
  TRACKPAD_SENS_MIN,
  applyScenePresetToForm,
  selectedAppId,
  applySessionStats,
  buildConnectOptions,
  buildStreamingViewportContent,
  clampHudRectPosition,
  clampStreamFps,
  clampViewportPan,
  computeEffectiveBackgroundFpsCap,
  computeKeyboardLift,
  computeLogicalResolution,
  computeMacOsMaxHidpiScale,
  computeNormalizedHudPosition,
  computeVideoPresentationStyle,
  computeViewportGesture,
  computeWindowResolution,
  createDefaultPlayForm,
  createInitialStats,
  createScenePresetFromForm,
  deleteCustomScenePreset,
  deriveEffectivePlayOptions,
  exportFullPlayBackup,
  formatScaleLabel,
  getViewportOrientation,
  loadCustomScenePresets,
  loadHudPosition,
  loadPlaySettings,
  mapHudModeToHudState,
  normalizePlaySettings,
  parseFullPlayBackup,
  resetStats,
  resolveHudAutoHideEdge,
  resolveHudPixelPosition,
  resolveStreamDimensions,
  sanitizeStreamResolution,
  saveCustomScenePresets,
  saveHudPosition,
  savePlaySettings,
  snapHudPositionToNearestEdge,
  snapScaleOption,
} from '../../src_assets/common/play/src/play_settings.js';
import { getVideoContentRect } from '../../src_assets/common/play/src/input_handler.js';

function createMemoryStorage() {
  const map = new Map();
  return {
    getItem: (k) => (map.has(k) ? map.get(k) : null),
    setItem: (k, v) => map.set(k, String(v)),
    removeItem: (k) => map.delete(k),
    raw: map,
  };
}

test('createDefaultPlayForm adapts touchMode and hudMode to pointer coarseness', () => {
  const desktop = createDefaultPlayForm({ isCoarsePointer: false });
  assert.equal(desktop.touchMode, 'direct');
  assert.equal(desktop.hudMode, 'expanded');
  assert.equal(desktop.bitrateMbps, 20);
  assert.equal(desktop.fps, 60);

  const mobile = createDefaultPlayForm({ isCoarsePointer: true });
  assert.equal(mobile.touchMode, 'ios');
  assert.equal(mobile.hudMode, 'collapsed');
});

test('normalizePlaySettings validates ranges, rounds sharpness, migrates cursorMode, and ignores invalid fields', () => {
  const defaults = createDefaultPlayForm({ isCoarsePointer: false });
  const normalized = normalizePlaySettings(
    {
      displayMode: 'fullscreen',
      resolution: '2560x1440',
      customWidth: 99999, // invalid -> default
      customHeight: 1440,
      fps: 75, // custom FPS
      bitrateMbps: 85,
      scale: 1.5,
      codec: 'hevc',
      fullRange: false,
      enableAbr: true,
      enableAdaptiveResolution: true,
      forceRelay: true,
      dynamicResize: false,
      useVdd: true,
      customScreenMode: 3,
      rendererMode: 'webgl',
      sharpness: 0.37, // rounds to nearest 0.05 -> 0.35
      scaleMode: 'native',
      packetsize: 1150,
      jitterMode: 'balanced',
      audioBitrateKbps: 128,
      audioPacketDurationMs: 10,
      volume: 74,
      hideLocalCursor: false, // migrates cursorMode to 'local' when cursorMode missing
      captureShortcuts: 'always',
      touchMode: 'trackpad',
      trackpadSensitivity: 2.2,
      hudMode: 'icon',
      appid: 42,
    },
    defaults
  );

  assert.equal(normalized.displayMode, 'fullscreen');
  assert.equal(normalized.resolution, '2560x1440');
  assert.equal(normalized.customWidth, defaults.customWidth);
  assert.equal(normalized.customHeight, 1440);
  assert.equal(normalized.fps, 75);
  assert.equal(normalized.bitrateMbps, 85);
  assert.equal(normalized.scale, 1.5);
  assert.equal(normalized.codec, 'hevc');
  assert.equal(normalized.fullRange, false);
  assert.equal(normalized.useVdd, true);
  assert.equal(normalized.customScreenMode, 3);
  assert.equal(normalized.rendererMode, 'webgl');
  assert.equal(normalized.sharpness, 0.35);
  assert.equal(normalized.scaleMode, 'native');
  assert.equal(normalized.packetsize, 1150);
  assert.equal(normalized.jitterMode, 'balanced');
  assert.equal(normalized.audioBitrateKbps, 128);
  assert.equal(normalized.audioPacketDurationMs, 10);
  assert.equal(normalized.volume, 74);
  assert.equal(normalized.cursorMode, 'local');
  assert.equal(normalized.hideLocalCursor, false);
  assert.equal(normalized.captureShortcuts, 'always');
  assert.equal(normalized.touchMode, 'trackpad');
  assert.equal(normalized.trackpadSensitivity, 2.2);
  assert.equal(normalized.hudMode, 'icon');
  assert.equal(normalized.appid, 42);

  // Rejects out-of-range / bogus values cleanly
  const rejected = normalizePlaySettings(
    {
      fps: 501,
      bitrateMbps: 999,
      scale: 4.0,
      codec: 'vp9',
      customScreenMode: 99,
      sharpness: 1.5,
      packetsize: 9999,
      audioBitrateKbps: 512,
      audioPacketDurationMs: 60,
      volume: -10,
      trackpadSensitivity: 9.0,
      appid: Number.NaN,
    },
    defaults
  );
  assert.equal(rejected.fps, defaults.fps);
  assert.equal(normalizePlaySettings({ fps: 14 }, defaults).fps, defaults.fps);
  assert.equal(normalizePlaySettings({ fps: 15 }, defaults).fps, 15);
  for (const fps of [240, 300, 500]) {
    assert.equal(normalizePlaySettings({ fps }, defaults).fps, fps);
  }
  assert.equal(normalizePlaySettings({ fps: 59.6 }, defaults).fps, 60);
  assert.equal(normalizePlaySettings({ fps: '75' }, defaults).fps, defaults.fps);
  assert.equal(rejected.bitrateMbps, defaults.bitrateMbps);
  assert.equal(rejected.scale, defaults.scale);
  assert.equal(rejected.codec, defaults.codec);
  assert.equal(rejected.customScreenMode, defaults.customScreenMode);
  assert.equal(rejected.sharpness, defaults.sharpness);
  assert.equal(rejected.packetsize, defaults.packetsize);
  assert.equal(rejected.audioBitrateKbps, defaults.audioBitrateKbps);
  assert.equal(rejected.audioPacketDurationMs, defaults.audioPacketDurationMs);
  assert.equal(rejected.volume, defaults.volume);
  assert.equal(rejected.trackpadSensitivity, defaults.trackpadSensitivity);
  assert.equal(rejected.appid, defaults.appid);
});

test('loadPlaySettings / savePlaySettings and loadHudPosition / saveHudPosition round-trip and survive corruption', () => {
  const storage = createMemoryStorage();
  const form = createDefaultPlayForm();
  form.bitrateMbps = 45;
  form.fps = 500;
  assert.equal(savePlaySettings(form, { storage }), true);
  const loaded = loadPlaySettings({ storage });
  assert.equal(loaded.bitrateMbps, 45);
  assert.equal(loaded.fps, 500);

  storage.setItem(PLAY_SETTINGS_STORAGE_KEY, '{corrupt json');
  const recovered = loadPlaySettings({ storage });
  assert.equal(recovered.bitrateMbps, 20);

  assert.deepEqual(loadHudPosition({ storage }), { custom: false, x: 0, y: 10 });
  assert.equal(saveHudPosition({ custom: true, x: 120.6, y: 34.2 }, { storage }), true);
  assert.deepEqual(loadHudPosition({ storage }), { custom: true, x: 121, y: 34 });

  assert.equal(saveHudPosition({ custom: false, x: 0, y: 10 }, { storage }), true);
  assert.equal(storage.getItem(HUD_POS_STORAGE_KEY), null);
  assert.deepEqual(loadHudPosition({ storage }), { custom: false, x: 0, y: 10 });

  storage.setItem(HUD_POS_STORAGE_KEY, JSON.stringify({ x: 'bad', y: 10 }));
  assert.deepEqual(loadHudPosition({ storage }), { custom: false, x: 0, y: 10 });
});

test('snapScaleOption and formatScaleLabel handle preset tolerance and custom scales', () => {
  assert.equal(snapScaleOption(1.33), HIDPI_SCALE_OPTIONS[2].value);
  assert.equal(formatScaleLabel(1.333333), '1.33×');
  assert.equal(formatScaleLabel(1.6), '1.6×');
  assert.equal(formatScaleLabel(0), '1.0×');
  assert.equal(computeMacOsMaxHidpiScale(1920, 1080), 2.0);
  assert.equal(computeMacOsMaxHidpiScale(1920, 1050), 2.0);
  assert.ok(Math.abs(computeMacOsMaxHidpiScale(1920, 912) - 912 / 526) < 1e-9);
  assert.equal(formatScaleLabel(computeMacOsMaxHidpiScale(1920, 912)), '1.73×');
  assert.equal(computeMacOsMaxHidpiScale(1170, 2390), 2.0);
  assert.equal(computeMacOsMaxHidpiScale(800, 480), 1.0);
});

test('application preferences survive reordering and still accept legacy indexes', () => {
  const apps = [{ id: 91, index: 0 }, { id: 87, index: 1 }];
  assert.equal(selectedAppId(apps, 1), 87);
  const reordered = [{ id: 87, index: 0 }, { id: 91, index: 1 }];
  assert.equal(selectedAppId(reordered, 87), 87);
  assert.equal(selectedAppId(reordered, 99), 99);
  assert.equal(selectedAppId([{ index: 4 }], 4), 4);
});

test('resolution, HiDPI logical preview, and buildConnectOptions respect capabilities gating', () => {
  assert.deepEqual(computeWindowResolution(1281, 721, 2), { width: 2562, height: 1442 });
  assert.deepEqual(resolveStreamDimensions({ resolution: 'window' }, { width: 1920, height: 1080 }), {
    width: 1920,
    height: 1080,
  });
  assert.deepEqual(
    resolveStreamDimensions({ resolution: 'custom', customWidth: 1921, customHeight: 1081 }, { width: 800, height: 600 }),
    { width: 1920, height: 1080 }
  );
  assert.deepEqual(resolveStreamDimensions({ resolution: '2560x1440' }, { width: 800, height: 600 }), {
    width: 2560,
    height: 1440,
  });
  assert.deepEqual(computeLogicalResolution(3840, 2160, 2.0), { width: 1920, height: 1080 });
  assert.equal(mapHudModeToHudState('icon'), 'icon');
  assert.equal(mapHudModeToHudState('collapsed'), 'compact');
  assert.equal(mapHudModeToHudState('expanded'), 'expanded');

  assert.equal(clampStreamFps(75), 75);
  assert.equal(clampStreamFps(165), 165);
  assert.equal(clampStreamFps(10), FPS_MIN);
  assert.equal(clampStreamFps(300), 300);
  assert.equal(FPS_MAX, 500);
  assert.equal(clampStreamFps(501), FPS_MAX);
  assert.equal(clampStreamFps(59.6), 60);
  assert.equal(clampStreamFps(''), 60);
  assert.equal(clampStreamFps(Number.NaN), 60);
  assert.equal(clampStreamFps(0), 60);
  assert.equal(clampStreamFps(null), 60);

  const form = createDefaultPlayForm();
  form.fps = 300;
  form.bitrateMbps = 700; // clamped to BITRATE_MAX_MBPS (500)
  form.scale = 1.5;
  form.useVdd = true;
  form.customScreenMode = 3;
  form.enableAdaptiveResolution = true;
  form.enableMic = true;
  form.enableClipboard = true;
  form.forceRelay = true;

  const winBuilt = buildConnectOptions(
    form,
    {
      micEnabled: true,
      clipboardEnabled: false,
      capabilities: {
        hidpiScale: false,
        virtualDisplay: true,
        adaptiveResolution: false,
      },
    },
    { width: 2560, height: 1440, iceServers: [{ urls: 'turn:example.com' }], hasTurnRelay: true }
  );
  assert.equal(winBuilt.bitrateMbps, BITRATE_MAX_MBPS);
  assert.equal(winBuilt.options.fps, 300);
  assert.equal(winBuilt.options.bitrateKbps, BITRATE_MAX_MBPS * 1000);
  assert.equal(winBuilt.options.scale, 1.0);
  assert.equal(winBuilt.options.useVdd, true);
  assert.equal(winBuilt.options.customScreenMode, 3);
  assert.equal(winBuilt.options.enableAdaptiveResolution, false);
  assert.equal(winBuilt.options.enableMic, true);
  assert.equal(winBuilt.options.enableClipboard, false);
  assert.equal(winBuilt.options.forceRelay, true);
});

test('stats helpers, HUD clamping, viewport gesture, and keyboard lift math behave accurately', () => {
  const stats = createInitialStats();
  applySessionStats(stats, {
    fps: 59.9,
    bitrateMbps: 18.5,
    rttMs: 4.2,
    decodeMs: 1.5,
    lossPct: 0.1,
    jitterMs: 0.4,
    jitterBufferMs: 2.1,
    framesDropped: 3,
    nackCount: 2,
    pliCount: 1,
    freezeCount: 0,
    idleFreezeCount: 12,
    videoWidth: 1920,
    videoHeight: 1080,
    renderWidth: 1920,
    renderHeight: 1080,
    iceRoute: 'direct',
    localCandidateType: 'host',
    remoteCandidateType: 'host',
    iceProtocol: 'udp',
  });
  assert.equal(stats.fps, 59.9);
  assert.equal(stats.idleFreezeCount, 12);
  assert.equal(stats.iceRoute, 'direct');

  resetStats(stats);
  assert.equal(stats.fps, 0);
  assert.equal(stats.idleFreezeCount, 0);
  assert.equal(stats.videoWidth, 0);
  assert.equal(stats.iceRoute, 'direct');

  assert.deepEqual(
    clampHudRectPosition({ x: -50, y: 900, width: 200, height: 40, viewportWidth: 1000, viewportHeight: 800, pad: 6 }),
    { x: 6, y: 754 }
  );

  assert.deepEqual(
    clampViewportPan({ scale: 2, panX: 999, panY: -999, viewportWidth: 1000, viewportHeight: 600 }),
    { panX: 500, panY: -300 }
  );

  const zoomed = computeViewportGesture({
    viewport: { scale: 1, panX: 0, panY: 0 },
    gesture: { scaleFactor: 2, panDx: 10, panDy: -10, cx: 500, cy: 300 },
    viewportWidth: 1000,
    viewportHeight: 600,
  });
  assert.equal(zoomed.scale, 2);
  assert.equal(zoomed.panX, 10);
  assert.equal(zoomed.panY, -10);

  const unzoomed = computeViewportGesture({
    viewport: zoomed,
    gesture: { scaleFactor: 0.4, cx: 500, cy: 300 },
    viewportWidth: 1000,
    viewportHeight: 600,
  });
  assert.deepEqual(unzoomed, { scale: 1, panX: 0, panY: 0 });

  assert.deepEqual(
    computeKeyboardLift({
      softKeyboardOpen: true,
      isStreaming: true,
      keyboardLiftEnabled: true,
      layoutHeight: 844,
      visualViewportHeight: 844,
      baselineHeight: 844,
      anchorY: 700,
      allowFallback: false,
    }),
    { liftY: null, needsFallbackTimer: true }
  );

  const lifted = computeKeyboardLift({
    softKeyboardOpen: true,
    isStreaming: true,
    keyboardLiftEnabled: true,
    layoutHeight: 844,
    visualViewportHeight: 500,
    visualViewportTop: 0,
    baselineHeight: 844,
    anchorY: 620,
    allowFallback: false,
  });
  assert.equal(lifted.needsFallbackTimer, false);
  assert.equal(lifted.liftY, -130);

  // Portrait split mode must never lift the video when soft keyboard opens
  assert.deepEqual(
    computeKeyboardLift({
      softKeyboardOpen: true,
      isStreaming: true,
      keyboardLiftEnabled: true,
      portraitSplitActive: true,
      layoutHeight: 844,
      visualViewportHeight: 500,
      visualViewportTop: 0,
      baselineHeight: 844,
      anchorY: 700,
      allowFallback: false,
    }),
    { liftY: 0, needsFallbackTimer: false }
  );
  assert.deepEqual(
    computeKeyboardLift({
      softKeyboardOpen: true,
      isStreaming: true,
      keyboardLiftEnabled: true,
      portraitSplitActive: true,
      layoutHeight: 844,
      visualViewportHeight: 844,
      baselineHeight: 844,
      anchorY: 700,
      allowFallback: true,
    }),
    { liftY: 0, needsFallbackTimer: false }
  );
});

test('sanitizeStreamResolution validates, clamps, and enforces even dimensions', () => {
  assert.equal(sanitizeStreamResolution(0, 1080), null);
  assert.equal(sanitizeStreamResolution('abc', 1080), null);
  assert.equal(sanitizeStreamResolution(1920, -100), null);
  assert.deepEqual(sanitizeStreamResolution(1921, 1081), { width: 1920, height: 1080 });
  assert.deepEqual(sanitizeStreamResolution(300, 200), { width: 640, height: 360 });
  assert.deepEqual(sanitizeStreamResolution(9999, 5000), { width: 7680, height: 4320 });
});

test('computeWindowResolution adapts to top pane in portrait split mode instead of full portrait height', () => {
  // Full portrait baseline: 390x844 @3x -> 1170x2532
  assert.deepEqual(computeWindowResolution(390, 844, 3, { portraitSplit: false }), {
    width: 1170,
    height: 2532,
  });

  // Portrait split default top inset (52px) & 58% top pane height -> (844 - 52) * 0.58 * 3 = 1378
  const splitPhone = computeWindowResolution(390, 844, 3, { portraitSplit: true });
  assert.deepEqual(splitPhone, { width: 1170, height: 1378 });
  assert.ok(splitPhone.height < 2532, 'portrait split height must be smaller than full portrait height');

  // Portrait split with notch/Dynamic Island safe-area top inset (e.g. 99px total paddingTop)
  assert.deepEqual(computeWindowResolution(390, 844, 3, { portraitSplit: true, topInsetPx: 99 }), {
    width: 1170,
    height: 1296,
  });

  // Low-DPR portrait split preserves top-pane aspect ratio when scaling up to min width (640)
  const lowDpr = computeWindowResolution(390, 844, 1, { portraitSplit: true });
  assert.equal(lowDpr.width, 640);
  assert.equal(lowDpr.height, 754);

  // Portrait tablet adapts to landscape-like top pane
  assert.deepEqual(computeWindowResolution(768, 1024, 2, { portraitSplit: true }), {
    width: 1536,
    height: 1128,
  });

  // Landscape viewport ignores portraitSplit flag and uses full window dimensions
  assert.deepEqual(computeWindowResolution(844, 390, 3, { portraitSplit: true }), {
    width: 2532,
    height: 1170,
  });

  // Fractional physical viewport floors to even so stream never overshoots stage by 1px
  assert.deepEqual(computeWindowResolution(1535.6, 730.2, 1.25), {
    width: 1918,
    height: 912,
  });
});

test('computeVideoPresentationStyle auto pixel-snaps near-1:1 fit windows and aligns integer physical pixels', () => {
  // Odd physical viewport (1051x647) with even stream (1050x646) in fit+contain mode snaps to exact 1:1
  const snappedOdd = computeVideoPresentationStyle({
    scaleMode: 'fit',
    videoFitMode: 'contain',
    videoWidth: 1050,
    videoHeight: 646,
    viewportWidth: 1051,
    viewportHeight: 647,
    dpr: 1,
  });
  assert.deepEqual(snappedOdd, {
    position: 'absolute',
    left: '0px',
    top: '0px',
    width: '1050px',
    height: '646px',
    objectFit: 'contain',
  });

  // Fractional DPR (1.25x): 1536x730.4 -> 1920x913 physical, 1920x912 stream -> exact integer physical pixels
  const snappedDpr = computeVideoPresentationStyle({
    scaleMode: 'fit',
    videoFitMode: 'contain',
    videoWidth: 1920,
    videoHeight: 912,
    viewportWidth: 1536,
    viewportHeight: 730.4,
    dpr: 1.25,
  });
  assert.equal(snappedDpr.position, 'absolute');
  assert.equal(snappedDpr.left, '0px');
  assert.equal(snappedDpr.top, '0px');
  assert.equal(snappedDpr.width, `${1920 / 1.25}px`);
  assert.equal(snappedDpr.height, `${912 / 1.25}px`);

  // Letterboxed ultrawide (2000x1084) with 1920x1080 stream: contain would stretch by only 4px -> snaps to 1:1
  const snappedLetterbox = computeVideoPresentationStyle({
    scaleMode: 'fit',
    videoFitMode: 'contain',
    videoWidth: 1920,
    videoHeight: 1080,
    viewportWidth: 2000,
    viewportHeight: 1084,
    dpr: 1,
  });
  assert.equal(snappedLetterbox.position, 'absolute');
  assert.equal(snappedLetterbox.left, '40px');
  assert.equal(snappedLetterbox.top, '2px');
  assert.equal(snappedLetterbox.width, '1920px');
  assert.equal(snappedLetterbox.height, '1080px');

  // Genuinely scaled fit (1280x720 in 2560x1440) keeps normal contain scaling
  assert.deepEqual(
    computeVideoPresentationStyle({
      scaleMode: 'fit',
      videoFitMode: 'contain',
      videoWidth: 1280,
      videoHeight: 720,
      viewportWidth: 2560,
      viewportHeight: 1440,
      dpr: 1,
    }),
    { objectFit: 'contain' }
  );

  // Explicit cover/fill modes do not auto-snap
  assert.deepEqual(
    computeVideoPresentationStyle({
      scaleMode: 'fit',
      videoFitMode: 'fill',
      videoWidth: 1920,
      videoHeight: 912,
      viewportWidth: 1920,
      viewportHeight: 913,
      dpr: 1,
    }),
    { objectFit: 'fill' }
  );

  // Explicit 1:1 (native) mode also uses integer physical-pixel centering when stream fits stage
  const nativeCentered = computeVideoPresentationStyle({
    scaleMode: 'native',
    videoWidth: 1920,
    videoHeight: 1080,
    viewportWidth: 1921,
    viewportHeight: 1081,
    dpr: 1,
  });
  assert.equal(nativeCentered.position, 'absolute');
  assert.equal(nativeCentered.left, '0px');
  assert.equal(nativeCentered.top, '0px');
  assert.equal(nativeCentered.width, '1920px');
  assert.equal(nativeCentered.height, '1080px');

  // Oversized stream in native mode stays bounded by viewport
  const nativeOversized = computeVideoPresentationStyle({
    scaleMode: 'native',
    videoWidth: 3840,
    videoHeight: 2160,
    viewportWidth: 1920,
    viewportHeight: 1080,
    dpr: 1,
  });
  assert.equal(nativeOversized.maxWidth, '100%');
  assert.equal(nativeOversized.maxHeight, '100%');
});

test('portraitSplitLayout defaults to false and normalizes strictly as boolean', () => {
  const defaults = createDefaultPlayForm();
  assert.equal(defaults.portraitSplitLayout, false);
  assert.equal(normalizePlaySettings({ portraitSplitLayout: true }, defaults).portraitSplitLayout, true);
  assert.equal(normalizePlaySettings({ portraitSplitLayout: 'yes' }, defaults).portraitSplitLayout, false);
});

test('orientation-aware normalized HUD position, safeArea clamping, and edge-docking stay stable across rotations', () => {
  const storage = createMemoryStorage();
  assert.equal(getViewportOrientation(390, 844), 'portrait');
  assert.equal(getViewportOrientation(844, 390), 'landscape');
  assert.ok(HUD_DOCK_EDGES.includes('left') && HUD_DOCK_EDGES.includes('right') && HUD_DOCK_EDGES.includes('top'));

  // Safe area aware clamping
  const clampedSafe = clampHudRectPosition({
    x: 0,
    y: 0,
    width: 120,
    height: 40,
    viewportWidth: 390,
    viewportHeight: 844,
    pad: 6,
    safeArea: { top: 47, right: 0, bottom: 34, left: 0 },
  });
  assert.deepEqual(clampedSafe, { x: 6, y: 53 });

  // Portrait edge-dock to right edge
  const portraitNorm = computeNormalizedHudPosition({
    x: 340,
    y: 420,
    width: 40,
    height: 40,
    viewportWidth: 390,
    viewportHeight: 844,
    safeArea: { top: 47, right: 0, bottom: 34, left: 0 },
    allowEdgeDock: true,
    edgeSnapThreshold: 24,
  });
  assert.equal(portraitNorm.dock, 'right');
  assert.equal(portraitNorm.rx, 1);
  assert.equal(portraitNorm.x, 350);

  // Landscape center-bottom free placement (no dock)
  const landscapeNorm = computeNormalizedHudPosition({
    x: 400,
    y: 200,
    width: 240,
    height: 40,
    viewportWidth: 844,
    viewportHeight: 390,
    safeArea: { top: 0, right: 47, bottom: 21, left: 47 },
    allowEdgeDock: false,
  });
  assert.equal(landscapeNorm.dock, 'none');
  assert.ok(landscapeNorm.rx > 0.5 && landscapeNorm.rx < 0.8);

  // Save both orientations independently
  assert.equal(saveHudPosition(portraitNorm, { storage, orientation: 'portrait' }), true);
  assert.equal(saveHudPosition(landscapeNorm, { storage, orientation: 'landscape' }), true);

  const loadedPortrait = loadHudPosition({ storage, orientation: 'portrait' });
  assert.equal(loadedPortrait.custom, true);
  assert.equal(loadedPortrait.dock, 'right');
  assert.equal(loadedPortrait.rx, 1);

  const loadedLandscape = loadHudPosition({ storage, orientation: 'landscape' });
  assert.equal(loadedLandscape.custom, true);
  assert.equal(loadedLandscape.dock, 'none');
  assert.equal(loadedLandscape.rx, landscapeNorm.rx);

  // Resolve pixel coords on a larger tablet portrait viewport without drift
  const resolvedIcon = resolveHudPixelPosition(loadedPortrait, {
    viewportWidth: 768,
    viewportHeight: 1024,
    width: 24,
    height: 48,
    safeArea: { top: 24, right: 0, bottom: 20, left: 0 },
    applyEdgeDock: true,
  });
  assert.equal(resolvedIcon.orientation, 'portrait');
  assert.equal(resolvedIcon.dock, 'right');
  assert.equal(resolvedIcon.x, 768 - 24);
  assert.ok(resolvedIcon.y > 400 && resolvedIcon.y < 600);

  // Resolve expanded pill (applyEdgeDock=false) keeps pill inside padded bounds
  const resolvedExpanded = resolveHudPixelPosition(loadedPortrait, {
    viewportWidth: 390,
    viewportHeight: 844,
    width: 300,
    height: 42,
    safeArea: { top: 47, right: 0, bottom: 34, left: 0 },
    pad: 6,
    applyEdgeDock: false,
  });
  assert.equal(resolvedExpanded.x, 390 - 300 - 6);

  // Rotating to landscape resolves the independent landscape coordinates
  const resolvedLand = resolveHudPixelPosition(loadedPortrait, {
    viewportWidth: 844,
    viewportHeight: 390,
    width: 240,
    height: 40,
    safeArea: { top: 0, right: 47, bottom: 21, left: 47 },
  });
  assert.equal(resolvedLand.orientation, 'landscape');
  assert.equal(resolvedLand.dock, 'none');
  assert.equal(resolvedLand.x, landscapeNorm.x);
  assert.equal(resolvedLand.y, landscapeNorm.y);

  // Resetting a single orientation leaves the other intact
  assert.equal(
    saveHudPosition({ custom: false, orientations: loadedPortrait.orientations }, { storage, orientation: 'portrait' }),
    true
  );
  assert.equal(loadHudPosition({ storage, orientation: 'portrait' }).custom, false);
  assert.equal(loadHudPosition({ storage, orientation: 'landscape' }).custom, true);
});

test('resolveHudAutoHideEdge and snapHudPositionToNearestEdge handle all edges and default top placement', () => {
  assert.equal(resolveHudAutoHideEdge({ custom: false }, { enabled: false, orientation: 'landscape' }), 'none');
  assert.equal(resolveHudAutoHideEdge({ custom: false }, { enabled: true, orientation: 'landscape' }), 'top');

  const multiOri = {
    custom: true,
    dock: 'left',
    orientations: {
      landscape: { custom: true, rx: 1, ry: 0.4, dock: 'right' },
      portrait: { custom: true, rx: 0.5, ry: 0.5, dock: 'none' },
    },
  };
  assert.equal(resolveHudAutoHideEdge(multiOri, { enabled: true, orientation: 'landscape' }), 'right');
  assert.equal(resolveHudAutoHideEdge(multiOri, { enabled: true, orientation: 'portrait' }), 'none');
  assert.equal(
    resolveHudAutoHideEdge(
      { custom: false, orientations: { portrait: { custom: true, rx: 0, ry: 0.5, dock: 'left' } } },
      { enabled: true, orientation: 'landscape' }
    ),
    'top'
  );

  const snapTop = snapHudPositionToNearestEdge({
    x: 420,
    y: 90,
    width: 400,
    height: 38,
    viewportWidth: 1280,
    viewportHeight: 720,
  });
  assert.equal(snapTop.dock, 'top');
  assert.equal(snapTop.y, 0);
  assert.equal(snapTop.ry, 0);

  const snapLeft = snapHudPositionToNearestEdge({
    x: 40,
    y: 340,
    width: 400,
    height: 38,
    viewportWidth: 1280,
    viewportHeight: 720,
  });
  assert.equal(snapLeft.dock, 'left');
  assert.equal(snapLeft.x, 0);
  assert.equal(snapLeft.rx, 0);

  const snapRight = snapHudPositionToNearestEdge({
    x: 840,
    y: 340,
    width: 400,
    height: 38,
    viewportWidth: 1280,
    viewportHeight: 720,
  });
  assert.equal(snapRight.dock, 'right');
  assert.equal(snapRight.x, 1280 - 400);
  assert.equal(snapRight.rx, 1);

  const snapBottom = snapHudPositionToNearestEdge({
    x: 440,
    y: 640,
    width: 400,
    height: 38,
    viewportWidth: 1280,
    viewportHeight: 720,
  });
  assert.equal(snapBottom.dock, 'bottom');
  assert.equal(snapBottom.y, 720 - 38);
  assert.equal(snapBottom.ry, 1);
});

test('resolveStreamDimensions adopts active host session resolution without stretching', () => {
  const portraitWindow = { width: 1170, height: 2390 };
  const formWindow = { ...createDefaultPlayForm(), resolution: 'window' };

  const adopted = resolveStreamDimensions(formWindow, portraitWindow, { width: 3440, height: 1440 });
  assert.deepEqual(adopted, { width: 3440, height: 1440, lockedToActive: true });

  // Odd active dimensions are rounded down to even
  const adoptedOdd = resolveStreamDimensions(formWindow, portraitWindow, { width: 2561, height: 1441 });
  assert.deepEqual(adoptedOdd, { width: 2560, height: 1440, lockedToActive: true });

  // Null or zero active resolution falls back cleanly to form/window resolution
  const normal = resolveStreamDimensions(formWindow, portraitWindow, null);
  assert.deepEqual(normal, { width: 1170, height: 2390 });
});

test('AV1 codec, 500Mbps cap, videoFitMode coordinate math, scene presets, and full backup roundtrip', () => {
  const storage = createMemoryStorage();
  const normalized = normalizePlaySettings({
    codec: 'av1',
    bitrateMbps: 300,
    videoFitMode: 'cover',
  });
  assert.equal(normalized.codec, 'av1');
  assert.equal(normalized.bitrateMbps, 300);
  assert.equal(normalized.videoFitMode, 'cover');

  const form = createDefaultPlayForm();
  applyScenePresetToForm(form, BUILTIN_SCENE_PRESETS[1], ['hevc', 'h264']); // esports_144
  assert.equal(form.fps, 144);
  assert.equal(form.bitrateMbps, 100);
  assert.equal(form.resolution, '2560x1440');

  // Custom preset save/load/delete
  form.codec = 'av1';
  form.bitrateMbps = 250;
  form.videoFitMode = 'fill';
  const custom = createScenePresetFromForm('Ultra LAN', form);
  assert.ok(custom && custom.name === 'Ultra LAN');
  assert.equal(saveCustomScenePresets([custom], { storage }), true);
  const loaded = loadCustomScenePresets({ storage });
  assert.equal(loaded.length, 1);
  assert.equal(loaded[0].patch.codec, 'av1');
  assert.equal(loaded[0].patch.bitrateMbps, 250);
  assert.equal(loaded[0].patch.videoFitMode, 'fill');

  // Applying an AV1 preset on a host without AV1 gracefully falls back to auto
  const formNoAv1 = createDefaultPlayForm();
  applyScenePresetToForm(formNoAv1, loaded[0], ['hevc', 'h264']);
  assert.equal(formNoAv1.codec, 'auto');
  assert.equal(deleteCustomScenePreset(loaded, custom.id).length, 0);

  // Storage keys and full backup export/import roundtrip & invalid/legacy schema rejection
  assert.equal(PLAY_SETTINGS_STORAGE_KEY, 'mizar.play.settings.v1');
  assert.equal(HUD_POS_STORAGE_KEY, 'mizar.play.hudPos.v1');
  assert.equal(PLAY_SCENE_PRESETS_STORAGE_KEY, 'mizar.play.scenePresets.v1');

  const backup = exportFullPlayBackup({
    form,
    customPresets: [custom],
    hudConfig: { scale: 1.1 },
    customButtons: { enabled: true },
  });
  assert.equal(backup.schema, 'mizar-play-backup');
  const parsed = parseFullPlayBackup(JSON.stringify(backup));
  assert.equal(parsed.ok, true);
  assert.equal(parsed.data.settings.bitrateMbps, 250);
  assert.equal(parsed.data.scenePresets.length, 1);
  assert.equal(parsed.data.hudConfig.scale, 1.1);
  assert.equal(parseFullPlayBackup(JSON.stringify({ ...backup, schema: 'lumen-play-backup' })).ok, false);
  assert.equal(parseFullPlayBackup('{"schema":"other"}').ok, false);
  assert.equal(parseFullPlayBackup('not json').ok, false);

  // getVideoContentRect math across contain / cover / fill on a 16:9 stream in an ultrawide 2000x800 box
  const mockVideo = {
    videoWidth: 1920,
    videoHeight: 1080,
    style: { objectFit: 'contain' },
    getBoundingClientRect: () => ({ left: 0, top: 0, width: 2000, height: 800 }),
  };
  const rContain = getVideoContentRect(mockVideo, 'contain');
  assert.ok(Math.abs(rContain.width - (800 * 16) / 9) < 0.5);
  assert.ok(rContain.left > 280);
  assert.equal(rContain.top, 0);

  const rCover = getVideoContentRect(mockVideo, 'cover');
  assert.equal(rCover.width, 2000);
  assert.ok(Math.abs(rCover.height - (2000 * 9) / 16) < 0.5);
  assert.ok(rCover.top < 0); // cropped top/bottom symmetrically

  const rFill = getVideoContentRect(mockVideo, 'fill');
  assert.deepEqual(rFill, { left: 0, top: 0, width: 2000, height: 800 });
});

test('background FPS limit settings normalize cleanly and compute effective caps', () => {
  const defaults = createDefaultPlayForm();
  assert.equal(defaults.backgroundFpsMode, 'off');
  assert.equal(defaults.backgroundFps, 10);

  const valid = normalizePlaySettings({ backgroundFpsMode: 'blur', backgroundFps: 5 }, defaults);
  assert.equal(valid.backgroundFpsMode, 'blur');
  assert.equal(valid.backgroundFps, 5);

  const invalid = normalizePlaySettings({ backgroundFpsMode: 'always', backgroundFps: 7 }, defaults);
  assert.equal(invalid.backgroundFpsMode, 'off');
  assert.equal(invalid.backgroundFps, 10);

  // Off never caps
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'off', backgroundFps: 5, streamFps: 60, isHidden: true, hasFocus: false }),
    0
  );

  // Hidden mode caps only when document is hidden, not on mere window blur
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'hidden', backgroundFps: 10, streamFps: 60, isHidden: false, hasFocus: false }),
    0
  );
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'hidden', backgroundFps: 10, streamFps: 60, isHidden: true, hasFocus: false }),
    10
  );

  // Blur mode caps on either blur or hidden, and clears when focused & visible
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'blur', backgroundFps: 15, streamFps: 60, isHidden: false, hasFocus: true }),
    0
  );
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'blur', backgroundFps: 15, streamFps: 60, isHidden: false, hasFocus: false }),
    15
  );
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'blur', backgroundFps: 1, streamFps: 60, isHidden: true, hasFocus: false }),
    1
  );

  // Never caps when selected background FPS >= active stream FPS
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'blur', backgroundFps: 30, streamFps: 30, isHidden: true, hasFocus: false }),
    0
  );
  assert.equal(
    computeEffectiveBackgroundFpsCap({ mode: 'blur', backgroundFps: 30, streamFps: 15, isHidden: true, hasFocus: false }),
    0
  );
});

test('buildStreamingViewportContent preserves viewport-fit=cover and disables pinch zoom without duplicate tokens', () => {
  assert.equal(
    buildStreamingViewportContent('width=device-width, initial-scale=1.0'),
    'width=device-width, initial-scale=1.0, viewport-fit=cover, maximum-scale=1.0, user-scalable=no'
  );
  assert.equal(
    buildStreamingViewportContent('width=device-width, initial-scale=1.0, viewport-fit=auto, user-scalable=yes'),
    'width=device-width, initial-scale=1.0, viewport-fit=cover, maximum-scale=1.0, user-scalable=no'
  );
  assert.equal(
    buildStreamingViewportContent(''),
    'width=device-width, initial-scale=1.0, viewport-fit=cover, maximum-scale=1.0, user-scalable=no'
  );
});

test('unlocked colorSpace, bitDepth, chromaSubsampling, and hdrMode normalize and propagate into connect/offer payloads', async () => {
  const { buildOfferPayload, normalizeServerCapabilities } = await import(
    '../../src_assets/common/play/src/webrtc_session.js'
  );
  const normalized = normalizePlaySettings({
    colorSpace: 'p3',
    bitDepth: 10,
    chromaSubsampling: '444',
    hdrMode: 'pq',
    fullRange: true,
  });
  assert.equal(normalized.colorSpace, 'p3');
  assert.equal(normalized.bitDepth, 10);
  assert.equal(normalized.chromaSubsampling, '444');
  assert.equal(normalized.hdrMode, 'pq');

  const invalid = normalizePlaySettings({
    colorSpace: 'invalid',
    bitDepth: 12,
    chromaSubsampling: '422',
    hdrMode: 'dv',
  });
  assert.equal(invalid.colorSpace, 'bt709');
  assert.equal(invalid.bitDepth, 8);
  assert.equal(invalid.chromaSubsampling, '420');
  assert.equal(invalid.hdrMode, 'sdr');

  const caps = normalizeServerCapabilities({
    platform: 'macos',
    capabilities: {
      displayP3: true,
      hdr: true,
      tenBit: { h264: false, hevc: true, av1: false },
      yuv444: { h264: false, hevc: true, av1: false },
      tenBitYuv444: { h264: false, hevc: true, av1: false },
    },
  });
  assert.equal(caps.displayP3, true);
  assert.equal(caps.hdr, true);
  assert.equal(caps.tenBit.hevc, true);
  assert.equal(caps.yuv444.hevc, true);
  assert.equal(caps.tenBitYuv444.hevc, true);

  const { options } = buildConnectOptions(
    normalized,
    { capabilities: caps, micEnabled: true, clipboardEnabled: true },
    { width: 1170, height: 2390, iceServers: [], hasTurnRelay: false }
  );
  assert.equal(options.colorSpace, 'p3');
  assert.equal(options.bitDepth, 10);
  assert.equal(options.chromaSubsampling, '444');
  assert.equal(options.hdrMode, 'pq');

  const payload = buildOfferPayload(options, 'v=0\r\n', { clientId: 'test-client-1' });
  assert.equal(payload.colorSpace, 'p3');
  assert.equal(payload.bitDepth, 10);
  assert.equal(payload.chromaSubsampling, '444');
  assert.equal(payload.hdrMode, 'pq');
});

test('deriveEffectivePlayOptions is pure (does not mutate persisted form) and schema constants stay aligned', () => {
  assert.deepEqual(TOUCH_MODES, ['ios', 'direct', 'trackpad']);
  assert.equal(SCALE_MIN, 1.0);
  assert.equal(SCALE_MAX, 2.0);
  assert.equal(SHARPNESS_MIN, 0);
  assert.equal(SHARPNESS_MAX, 0.75);
  assert.equal(TRACKPAD_SENS_MIN, 0.6);
  assert.equal(TRACKPAD_SENS_MAX, 3.0);

  const form = createDefaultPlayForm();
  form.enableMic = true;
  form.enableClipboard = true;
  form.forceRelay = true;
  form.codec = 'av1';
  form.appid = 42;

  const effective = deriveEffectivePlayOptions(form, {
    micEnabled: false,
    clipboardEnabled: false,
    hasTurnRelay: false,
    codecs: ['h264', 'hevc'],
    apps: [{ index: 1, name: 'Desktop' }],
  });

  // Derived options reflect host limits...
  assert.equal(effective.enableMic, false);
  assert.equal(effective.enableClipboard, false);
  assert.equal(effective.forceRelay, false);
  assert.equal(effective.codec, 'auto');
  assert.equal(effective.appid, 1);

  // ...while persisted user preferences on form remain untouched
  assert.equal(form.enableMic, true);
  assert.equal(form.enableClipboard, true);
  assert.equal(form.forceRelay, true);
  assert.equal(form.codec, 'av1');
  assert.equal(form.appid, 42);
});

test('saveHudPosition reuses in-memory orientation cache without re-reading storage.getItem', () => {
  const backing = createMemoryStorage();
  let getItemCalls = 0;
  const storage = {
    getItem(k) {
      getItemCalls += 1;
      return backing.getItem(k);
    },
    setItem: backing.setItem,
    removeItem: backing.removeItem,
  };

  loadHudPosition({ storage, orientation: 'landscape' });
  const readsAfterLoad = getItemCalls;

  saveHudPosition({ custom: true, x: 100, y: 20, rx: 0.2, ry: 0.1, dock: 'top' }, { storage, orientation: 'landscape' });
  saveHudPosition({ custom: true, x: 40, y: 80, rx: 0.5, ry: 0.3, dock: 'none' }, { storage, orientation: 'portrait' });
  assert.equal(getItemCalls, readsAfterLoad, 'saveHudPosition must not re-read localStorage on writes');

  const landscape = loadHudPosition({ storage, orientation: 'landscape' });
  const portrait = loadHudPosition({ storage, orientation: 'portrait' });
  assert.equal(landscape.custom, true);
  assert.equal(landscape.rx, 0.2);
  assert.equal(portrait.custom, true);
  assert.equal(portrait.rx, 0.5);
});
