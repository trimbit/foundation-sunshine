import assert from 'node:assert/strict';
import test from 'node:test';
import { ReconnectController } from '../../src_assets/common/play/src/reconnect_controller.js';
import { WebRtcStreamSession } from '../../src_assets/common/play/src/webrtc_session.js';

function createFakeClock(startMs = 1000) {
  let nowMs = startMs;
  let nextId = 1;
  const timers = new Map();

  const setTimeoutFn = (fn, ms) => {
    const id = nextId++;
    timers.set(id, { id, fn, at: nowMs + Math.max(0, ms), interval: null });
    return id;
  };
  const clearTimeoutFn = (id) => {
    timers.delete(id);
  };
  const setIntervalFn = (fn, ms) => {
    const id = nextId++;
    const step = Math.max(1, ms);
    timers.set(id, { id, fn, at: nowMs + step, interval: step });
    return id;
  };
  const clearIntervalFn = (id) => {
    timers.delete(id);
  };

  const advance = async (ms) => {
    const target = nowMs + ms;
    while (true) {
      let earliest = null;
      for (const entry of timers.values()) {
        if (entry.at <= target && (!earliest || entry.at < earliest.at)) {
          earliest = entry;
        }
      }
      if (!earliest) break;
      nowMs = earliest.at;
      if (earliest.interval !== null) {
        earliest.at = nowMs + earliest.interval;
      } else {
        timers.delete(earliest.id);
      }
      earliest.fn();
      await Promise.resolve();
      await Promise.resolve();
    }
    nowMs = target;
  };

  return {
    now: () => nowMs,
    setTimeoutFn,
    clearTimeoutFn,
    setIntervalFn,
    clearIntervalFn,
    advance,
    pendingCount: () => timers.size,
  };
}

test('ReconnectController retries with backoff and resets on onConnected', async () => {
  const clock = createFakeClock();
  const attempts = [];
  let shouldSucceed = false;

  const ctrl = new ReconnectController({
    ...clock,
    backoffMs: [500, 1000, 2000],
    shouldReconnect: () => true,
    getHealth: () => 'dead',
    doReconnect: async ({ attempt }) => {
      attempts.push(attempt);
      if (shouldSucceed) return { ok: true };
      return { ok: false, error: `fail-${attempt}` };
    },
  });

  ctrl.onConnectionLost('WebRTC connection failed');
  assert.equal(ctrl.getSnapshot().status, 'scheduled');

  await clock.advance(500);
  assert.deepEqual(attempts, [1]);
  assert.equal(ctrl.getSnapshot().status, 'scheduled');
  assert.equal(ctrl.getSnapshot().lastError, 'fail-1');

  shouldSucceed = true;
  await clock.advance(1000);
  assert.deepEqual(attempts, [1, 2]);
  assert.equal(ctrl.getSnapshot().status, 'idle');
  assert.equal(ctrl.getSnapshot().attempt, 2);

  ctrl.onConnected();
  assert.equal(ctrl.getSnapshot().attempt, 0);
  assert.equal(ctrl.getSnapshot().lastError, '');
  assert.equal(clock.pendingCount(), 0);
});

test('a transport failure during negotiation wins over a late successful offer', async () => {
  const clock = createFakeClock();
  let calls = 0;
  const ctrl = new ReconnectController({
    ...clock,
    backoffMs: [100, 200],
    shouldReconnect: () => true,
    doReconnect: async () => {
      if (++calls === 1) ctrl.onConnectionLost('ICE failed');
      return { ok: true };
    },
  });
  ctrl.triggerManualReconnect();
  await clock.advance(0);
  assert.equal(ctrl.getSnapshot().lastError, 'ICE failed');
  assert.equal(ctrl.getSnapshot().status, 'scheduled');
  await clock.advance(200);
  assert.equal(calls, 2);
  ctrl.onConnected();
  assert.equal(ctrl.getSnapshot().attempt, 0);
  ctrl.destroy();
});

test('ReconnectController respects maxAttempts even when offer succeeds before ICE fails', async () => {
  const clock = createFakeClock();
  let calls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    backoffMs: [200, 400],
    shouldReconnect: () => true,
    getHealth: () => 'dead',
    doReconnect: async () => {
      calls += 1;
      return { ok: true };
    },
  });

  ctrl.onConnectionLost('ICE failed');
  await clock.advance(200);
  assert.equal(calls, 1);
  assert.equal(ctrl.getSnapshot().status, 'idle');

  // ICE fails again before onConnected ever fires
  ctrl.onConnectionLost('ICE failed again');
  await clock.advance(400);
  assert.equal(calls, 2);

  // Third failure hits maxAttempts without infinite looping
  ctrl.onConnectionLost('ICE failed 3rd');
  assert.equal(ctrl.getSnapshot().status, 'exhausted');
  await clock.advance(5000);
  assert.equal(calls, 2);
});

test('ReconnectController defers retries while hidden and reconnects once on iOS foreground resume', async () => {
  const clock = createFakeClock();
  let hidden = true;
  let health = 'dead';
  let reconnectCalls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    backoffMs: [500, 1000],
    resumeSettleMs: 250,
    shouldReconnect: () => true,
    isHidden: () => hidden,
    getHealth: () => health,
    doReconnect: async () => {
      reconnectCalls += 1;
      health = 'healthy';
      return { ok: true };
    },
  });

  ctrl.onVisibilityHidden();
  ctrl.onConnectionLost('Background freeze');
  assert.equal(ctrl.getSnapshot().status, 'waiting_foreground');

  await clock.advance(30000);
  assert.equal(reconnectCalls, 0);

  // Back-to-back pageshow + visibilitychange should schedule only one reconnect
  hidden = false;
  ctrl.onForegroundResume();
  ctrl.onForegroundResume();
  assert.equal(ctrl.getSnapshot().status, 'scheduled');

  await clock.advance(250);
  assert.equal(reconnectCalls, 1);
  assert.equal(ctrl.getSnapshot().status, 'idle');
});

test('ReconnectController handles pagehide -> pageshow resume flow', async () => {
  const clock = createFakeClock();
  let hidden = true;
  let reconnectCalls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    resumeSettleMs: 200,
    shouldReconnect: () => true,
    isHidden: () => hidden,
    getHealth: () => 'closed',
    doReconnect: async () => {
      reconnectCalls += 1;
      return { ok: true };
    },
  });

  ctrl.markPendingForegroundReconnect();
  assert.equal(ctrl.getSnapshot().status, 'waiting_foreground');

  hidden = false;
  ctrl.onForegroundResume();
  await clock.advance(200);
  assert.equal(reconnectCalls, 1);
});

test('ReconnectController resumes healthy session with IDR and catches delayed stale death', async () => {
  const clock = createFakeClock();
  let hidden = false;
  let health = 'healthy';
  let healthyResumeCalls = 0;
  let reconnectCalls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    resumeLivenessBackgroundThresholdMs: 3000,
    resumeLivenessCheckDelayMs: 1500,
    shouldReconnect: () => true,
    isHidden: () => hidden,
    getHealth: () => health,
    onResumeHealthy: () => {
      healthyResumeCalls += 1;
    },
    doReconnect: async () => {
      reconnectCalls += 1;
      return { ok: true };
    },
  });

  hidden = true;
  ctrl.onVisibilityHidden();
  await clock.advance(6000);

  hidden = false;
  ctrl.onForegroundResume();
  assert.equal(healthyResumeCalls, 1);
  assert.equal(reconnectCalls, 0);

  // Simulate Safari discovering dead session 1s after foregrounding
  await clock.advance(1000);
  health = 'dead';
  await clock.advance(500);
  assert.equal(reconnectCalls, 1);
});

test('ReconnectController uses shorter grace period when resuming in disconnected state', async () => {
  const clock = createFakeClock();
  let health = 'disconnected';
  let reconnectCalls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    disconnectedGraceMs: 4000,
    resumeDisconnectedGraceMs: 1200,
    shouldReconnect: () => true,
    getHealth: () => health,
    doReconnect: async () => {
      reconnectCalls += 1;
      return { ok: true };
    },
  });

  ctrl.onForegroundResume();
  await clock.advance(1000);
  assert.equal(reconnectCalls, 0);

  await clock.advance(200);
  assert.equal(reconnectCalls, 1);
});

test('ReconnectController pauses while offline and resumes immediately on online', async () => {
  const clock = createFakeClock();
  let online = false;
  let reconnectCalls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    resumeSettleMs: 250,
    shouldReconnect: () => true,
    isOnline: () => online,
    getHealth: () => 'dead',
    doReconnect: async () => {
      reconnectCalls += 1;
      return { ok: true };
    },
  });

  ctrl.onConnectionLost('Offline');
  assert.equal(ctrl.getSnapshot().status, 'waiting_online');
  await clock.advance(10000);
  assert.equal(reconnectCalls, 0);

  online = true;
  ctrl.onOnline();
  await clock.advance(250);
  assert.equal(reconnectCalls, 1);
});

test('ReconnectController cancel() prevents stale in-flight failure from scheduling retries', async () => {
  const clock = createFakeClock();
  let resolveAttempt;
  let calls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    backoffMs: [300, 600],
    shouldReconnect: () => true,
    getHealth: () => 'dead',
    doReconnect: () =>
      new Promise((resolve) => {
        calls += 1;
        resolveAttempt = resolve;
      }),
  });

  ctrl.triggerManualReconnect();
  assert.equal(ctrl.getSnapshot().status, 'attempting');
  assert.equal(calls, 1);

  // User clicks Disconnect mid-flight
  ctrl.cancel();
  assert.equal(ctrl.getSnapshot().status, 'idle');

  resolveAttempt({ ok: false, error: 'network error' });
  await Promise.resolve();
  await Promise.resolve();
  assert.equal(ctrl.getSnapshot().status, 'idle');
  assert.equal(clock.pendingCount(), 0);
});

test('ReconnectController skips automatic retries when disabled but still supports manual trigger', async () => {
  const clock = createFakeClock();
  let calls = 0;

  const ctrl = new ReconnectController({
    ...clock,
    isEnabled: () => false,
    shouldReconnect: () => true,
    getHealth: () => 'dead',
    doReconnect: async () => {
      calls += 1;
      return { ok: true };
    },
  });

  ctrl.onConnectionLost('dropped');
  await clock.advance(10000);
  assert.equal(calls, 0);
  assert.equal(ctrl.getSnapshot().status, 'idle');

  ctrl.triggerManualReconnect();
  await Promise.resolve();
  assert.equal(calls, 1);
});

test('WebRtcStreamSession.getConnectionHealth classifies connection states accurately', () => {
  const session = new WebRtcStreamSession();
  assert.equal(session.getConnectionHealth(), 'closed');

  session.pc = { connectionState: 'connected', iceConnectionState: 'connected' };
  session.controlChannel = { readyState: 'open' };
  assert.equal(session.getConnectionHealth(), 'healthy');

  session.pc.connectionState = 'disconnected';
  assert.equal(session.getConnectionHealth(), 'disconnected');

  session.pc.connectionState = 'connected';
  session.controlChannel.readyState = 'closed';
  assert.equal(session.getConnectionHealth(), 'dead');

  session.controlChannel.readyState = 'open';
  session.pc.iceConnectionState = 'failed';
  assert.equal(session.getConnectionHealth(), 'dead');

  session.pc.iceConnectionState = 'checking';
  session.pc.connectionState = 'connecting';
  assert.equal(session.getConnectionHealth(), 'connecting');

  session.closed = true;
  assert.equal(session.getConnectionHealth(), 'closed');
});

test('ReconnectController ticks countdown once per second (1000ms interval, no 250ms polling)', async () => {
  const clock = createFakeClock(0);
  const intervals = [];
  const snapshots = [];
  const ctrl = new ReconnectController({
    ...clock,
    setIntervalFn(fn, ms) {
      intervals.push(ms);
      return clock.setIntervalFn(fn, ms);
    },
    backoffMs: [3000],
    shouldReconnect: () => true,
    getHealth: () => 'dead',
    onStateChange: (snap) => snapshots.push({ t: clock.now(), sec: snap.countdownSec, status: snap.status }),
    doReconnect: async () => ({ ok: true }),
  });

  ctrl.onConnectionLost('ICE dropped');
  assert.deepEqual(intervals, [1000]);
  await clock.advance(999);
  assert.equal(ctrl.getSnapshot().countdownSec, 3);
  await clock.advance(1);
  assert.equal(ctrl.getSnapshot().countdownSec, 2);
  await clock.advance(1000);
  assert.equal(ctrl.getSnapshot().countdownSec, 1);
  await clock.advance(1000);
  assert.equal(ctrl.getSnapshot().status, 'idle');
  assert.equal(clock.pendingCount(), 0);
});

test('WebRtcStreamSession deduplicates fatal disconnect callbacks across connection, ICE, and control channel events', () => {
  const errors = [];
  const session = new WebRtcStreamSession({
    onError: (msg) => errors.push(msg),
  });
  session.started = true;
  session.closed = false;

  assert.equal(session._reportFatalDisconnect('WebRTC connection failed'), true);
  assert.equal(session._reportFatalDisconnect('ICE connection failed'), false);
  assert.equal(session._reportFatalDisconnect('Control channel closed unexpectedly'), false);
  assert.deepEqual(errors, ['WebRTC connection failed']);
});
