import test from 'node:test';
import assert from 'node:assert/strict';

import {
  CURSOR_MODE_LOCAL,
  CURSOR_MODE_REMOTE,
  buildCssCursorValue,
  createCursorShapeCache,
  normalizeCursorMode,
  parseCursorShape,
  resolveEffectiveCursorMode,
  shouldSyncCursorShape,
  shouldUseVirtualTouchCursor,
  stepVirtualCursorNormalized,
  supportsLocalCursorMode,
} from '../../src_assets/common/play/src/cursor_controller.js';
import { StreamInputHandler } from '../../src_assets/common/play/src/input_handler.js';

const SAMPLE_PNG_B64 = 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=';

test('normalizeCursorMode handles explicit values and legacy hideLocalCursor migration', () => {
  assert.equal(normalizeCursorMode('local'), CURSOR_MODE_LOCAL);
  assert.equal(normalizeCursorMode('remote'), CURSOR_MODE_REMOTE);
  assert.equal(normalizeCursorMode(undefined, false), CURSOR_MODE_LOCAL);
  assert.equal(normalizeCursorMode(undefined, true), CURSOR_MODE_REMOTE);
  assert.equal(normalizeCursorMode('bogus', undefined), CURSOR_MODE_REMOTE);
});

test('resolveEffectiveCursorMode forces remote cursor during gaming or pointer lock', () => {
  assert.equal(
    resolveEffectiveCursorMode({ mode: CURSOR_MODE_LOCAL, mouseMode: 'desktop', pointerLocked: false }),
    CURSOR_MODE_LOCAL,
  );
  assert.equal(
    resolveEffectiveCursorMode({ mode: CURSOR_MODE_LOCAL, mouseMode: 'gaming', pointerLocked: false }),
    CURSOR_MODE_REMOTE,
  );
  assert.equal(
    resolveEffectiveCursorMode({ mode: CURSOR_MODE_LOCAL, mouseMode: 'desktop', pointerLocked: true }),
    CURSOR_MODE_REMOTE,
  );
  assert.equal(
    resolveEffectiveCursorMode({ mode: CURSOR_MODE_REMOTE, mouseMode: 'desktop', pointerLocked: false }),
    CURSOR_MODE_REMOTE,
  );
});

test('supportsLocalCursorMode disables local cursor on iPhone, iPadOS desktop UA, and touch-only devices', () => {
  assert.equal(
    supportsLocalCursorMode({
      userAgent: 'Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15',
      platform: 'iPhone',
      maxTouchPoints: 5,
      hasFineHoverPointer: false,
    }),
    false,
  );
  // iPadOS Safari reports MacIntel with maxTouchPoints > 1
  assert.equal(
    supportsLocalCursorMode({
      userAgent: 'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15',
      platform: 'MacIntel',
      maxTouchPoints: 5,
      hasFineHoverPointer: true,
    }),
    false,
  );
  assert.equal(
    supportsLocalCursorMode({
      userAgent: 'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36',
      platform: 'MacIntel',
      maxTouchPoints: 0,
      hasFineHoverPointer: true,
    }),
    true,
  );
  assert.equal(
    supportsLocalCursorMode({
      userAgent: 'Mozilla/5.0 (Linux; Android 15)',
      platform: 'Linux armv8l',
      maxTouchPoints: 5,
      hasFineHoverPointer: false,
    }),
    false,
  );
});

test('buildCssCursorValue clamps hotspot and rejects invalid payloads', () => {
  assert.equal(buildCssCursorValue({ visible: false }), 'none');
  assert.equal(
    buildCssCursorValue({
      visible: true,
      width: 24,
      height: 24,
      hotX: 4,
      hotY: 2,
      pngBase64: SAMPLE_PNG_B64,
    }),
    `url("data:image/png;base64,${SAMPLE_PNG_B64}") 4 2, auto`,
  );
  assert.equal(
    buildCssCursorValue({
      visible: true,
      width: 16,
      height: 16,
      hotX: 99,
      hotY: -5,
      pngBase64: SAMPLE_PNG_B64,
    }),
    `url("data:image/png;base64,${SAMPLE_PNG_B64}") 15 0, auto`,
  );
  // Reject non-base64 injection payloads and oversize cursors
  assert.equal(
    buildCssCursorValue({
      visible: true,
      width: 24,
      height: 24,
      hotX: 0,
      hotY: 0,
      pngBase64: 'abc"); background: red; //',
    }),
    'auto',
  );
  assert.equal(
    buildCssCursorValue({
      visible: true,
      width: 256,
      height: 256,
      hotX: 0,
      hotY: 0,
      pngBase64: SAMPLE_PNG_B64,
    }),
    'auto',
  );
});

test('createCursorShapeCache caches hashes with LRU eviction and handles hidden cursor', () => {
  const cache = createCursorShapeCache(2);

  const first = cache.applyMessage({
    visible: true,
    hash: 'h1',
    width: 16,
    height: 16,
    hotX: 1,
    hotY: 2,
    pngBase64: SAMPLE_PNG_B64,
  });
  assert.ok(first);
  assert.equal(first.visible, true);
  assert.match(first.cssValue, /^url\("data:image\/png;base64,/);
  assert.equal(cache.size(), 1);

  // Hash-only reactivation hits cache
  const reactivated = cache.applyMessage({ visible: true, hash: 'h1' });
  assert.deepEqual(reactivated, first);

  // Add two more shapes to evict oldest ('h2' survives if 'h1' wasn't touched, wait: h1 was just touched!)
  cache.applyMessage({
    visible: true,
    hash: 'h2',
    width: 16,
    height: 16,
    hotX: 0,
    hotY: 0,
    pngBase64: SAMPLE_PNG_B64,
  });
  // Touch h1 again so h2 is LRU
  assert.ok(cache.applyMessage({ visible: true, hash: 'h1' }));
  cache.applyMessage({
    visible: true,
    hash: 'h3',
    width: 16,
    height: 16,
    hotX: 3,
    hotY: 3,
    pngBase64: SAMPLE_PNG_B64,
  });
  assert.equal(cache.size(), 2);
  assert.equal(cache.applyMessage({ visible: true, hash: 'h2' }), null);
  assert.ok(cache.applyMessage({ visible: true, hash: 'h1' }));
  assert.ok(cache.applyMessage({ visible: true, hash: 'h3' }));

  // Hidden cursor message
  assert.deepEqual(cache.applyMessage({ visible: false }), {
    visible: false,
    hash: null,
    cssValue: 'none',
    dataUrl: null,
    width: 0,
    height: 0,
    hotX: 0,
    hotY: 0,
  });

  cache.clear();
  assert.equal(cache.size(), 0);
  assert.equal(cache.applyMessage({ visible: true, hash: 'h1' }), null);
});

test('shouldUseVirtualTouchCursor and shouldSyncCursorShape enable mobile trackpad local cursor', () => {
  // Mobile/iOS in local + trackpad mode -> render client virtual cursor AND sync macOS cursor shape
  assert.equal(
    shouldUseVirtualTouchCursor({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: false,
      touchMode: 'trackpad',
    }),
    true,
  );
  assert.equal(
    shouldSyncCursorShape({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: false,
      touchMode: 'trackpad',
    }),
    true,
  );

  // Mobile/iOS in local + ios/direct mode -> keep remote cursor hidden without virtual cursor overlay
  assert.equal(
    shouldUseVirtualTouchCursor({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: false,
      touchMode: 'ios',
    }),
    false,
  );
  assert.equal(
    shouldSyncCursorShape({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: false,
      touchMode: 'direct',
    }),
    false,
  );

  // Desktop browser uses native CSS cursor, never virtual touch cursor overlay
  assert.equal(
    shouldUseVirtualTouchCursor({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: true,
      touchMode: 'trackpad',
    }),
    false,
  );
  assert.equal(
    shouldSyncCursorShape({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_LOCAL,
      localCursorSupported: true,
      touchMode: 'direct',
    }),
    true,
  );

  // Remote mode disables both
  assert.equal(
    shouldUseVirtualTouchCursor({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_REMOTE,
      localCursorSupported: false,
      touchMode: 'trackpad',
    }),
    false,
  );
  assert.equal(
    shouldSyncCursorShape({
      capabilitiesLocalCursor: true,
      effectiveCursorMode: CURSOR_MODE_REMOTE,
      localCursorSupported: false,
      touchMode: 'trackpad',
    }),
    false,
  );
});

test('parseCursorShape exposes dimensions, hotspot, and dataUrl for DOM cursor overlay', () => {
  const parsed = parseCursorShape({
    visible: true,
    width: 24,
    height: 32,
    hotX: 5,
    hotY: 7,
    pngBase64: SAMPLE_PNG_B64,
  });
  assert.deepEqual(parsed, {
    visible: true,
    cssValue: `url("data:image/png;base64,${SAMPLE_PNG_B64}") 5 7, auto`,
    dataUrl: `data:image/png;base64,${SAMPLE_PNG_B64}`,
    width: 24,
    height: 32,
    hotX: 5,
    hotY: 7,
  });
  assert.equal(parseCursorShape({ visible: true, width: 0, height: 16, pngBase64: SAMPLE_PNG_B64 }), null);
});

test('stepVirtualCursorNormalized moves isotropically in CSS pixels and clamps to [0, 1]', () => {
  const next = stepVirtualCursorNormalized({
    normX: 0.5,
    normY: 0.5,
    dxCss: 100,
    dyCss: -200,
    contentWidth: 400,
    contentHeight: 800,
  });
  assert.equal(next.normX, 0.75);
  assert.equal(next.normY, 0.25);

  const clamped = stepVirtualCursorNormalized({
    normX: 0.9,
    normY: 0.1,
    dxCss: 500,
    dyCss: -500,
    contentWidth: 400,
    contentHeight: 800,
  });
  assert.deepEqual(clamped, { normX: 1, normY: 0 });
});

test('StreamInputHandler virtualTrackpadCursor moves local cursor and sends absolute mouse packets', () => {
  const motionPackets = [];
  const controlPackets = [];
  const cursorMoves = [];

  const videoEl = {
    videoWidth: 1400,
    videoHeight: 2800,
    style: { objectFit: 'contain' },
    getBoundingClientRect: () => ({ left: 0, top: 0, width: 350, height: 700 }),
  };

  const handler = new StreamInputHandler({
    targetEl: { addEventListener() {}, removeEventListener() {} },
    videoEl,
    session: {
      negotiated: { width: 1400, height: 2800 },
      sendMotionBinary: (pkt) => motionPackets.push(pkt),
      sendControlBinary: (pkt) => controlPackets.push(pkt),
    },
    onVirtualCursorMove: (pos) => cursorMoves.push(pos),
    options: {
      touchMode: 'trackpad',
      trackpadSensitivity: 1.0,
      virtualTrackpadCursor: true,
    },
  });

  // Single-finger trackpad swipe of (+35px, +70px) from center (0.5, 0.5) -> (0.6, 0.6)
  const makeTouch = (x, y) => ({ identifier: 1, clientX: x, clientY: y, target: {} });
  handler._handleTouchStart({
    target: {},
    touches: [makeTouch(100, 200)],
    preventDefault() {},
  });
  handler._handleTouchMove({
    target: {},
    touches: [makeTouch(135, 270)],
    preventDefault() {},
  });

  assert.equal(cursorMoves.length, 1);
  assert.ok(Math.abs(cursorMoves[0].normX - 0.6) < 1e-6);
  assert.ok(Math.abs(cursorMoves[0].normY - 0.6) < 1e-6);
  assert.ok(Math.abs(cursorMoves[0].screenX - 210) < 1e-6);
  assert.ok(Math.abs(cursorMoves[0].screenY - 420) < 1e-6);

  // Absolute mouse move packet (magic 0x00000005, x=840, y=1680, refW=1400, refH=2800)
  assert.equal(motionPackets.length, 1);
  const dv = new DataView(motionPackets[0].buffer, motionPackets[0].byteOffset, motionPackets[0].byteLength);
  assert.equal(dv.getUint32(4, true), 0x00000005);
  assert.equal(dv.getInt16(8, false), 840);
  assert.equal(dv.getInt16(10, false), 1680);
  assert.equal(dv.getInt16(14, false), 1400);
  assert.equal(dv.getInt16(16, false), 2800);
});
