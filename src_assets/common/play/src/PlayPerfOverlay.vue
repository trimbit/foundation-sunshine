<template>
  <!-- Objective, Directly Draggable Performance Telemetry Overlay (Ctrl+Alt+Shift+S) -->
  <div
    v-if="show"
    ref="overlayRef"
    data-play-ui-surface="perf-overlay"
    class="play-perf-overlay"
    :class="[`play-perf-mode-${effectiveMode}`, { 'play-perf-dragging': dragging }]"
    :style="overlayStyle"
    @pointerdown.stop="onDragPointerDown"
    @pointermove.stop="onDragPointerMove"
    @pointerup.stop="onDragPointerUp"
    @pointercancel.stop="onDragPointerUp"
    @click.stop
  >
    <!-- Header Bar -->
    <div class="play-perf-head">
      <strong class="play-perf-codec">{{ codecBadgeLabel || (negotiated?.codec || '').toUpperCase() || 'STREAM' }}</strong>
      <span v-if="effectiveMode === 'compact'" class="play-perf-inline-metrics">
        <span>{{ Math.round(stats.fps || 0) }} fps</span>
        <span>·</span>
        <span>{{ (stats.bitrateMbps || 0).toFixed(1) }} Mbps</span>
        <span>·</span>
        <span>{{ (stats.rttMs || 0).toFixed(0) }} ms</span>
      </span>
      <span v-else class="play-perf-res">
        {{ stats.videoWidth || negotiated?.width }}×{{ stats.videoHeight || negotiated?.height }}
      </span>
      <div class="play-perf-mode-tabs" @pointerdown.stop>
        <button
          v-for="m in MODE_ITEMS"
          :key="m.id"
          type="button"
          class="play-perf-tab"
          :class="{ active: effectiveMode === m.id }"
          @click.stop="emit('update:mode', m.id)"
        >
          {{ $t(m.i18nKey) }}
        </button>
      </div>
    </div>

    <!-- Objective Live SVG Sparklines -->
    <div v-if="effectiveMode !== 'compact'" class="play-perf-sparks">
      <div class="play-perf-spark-item">
        <div class="play-perf-spark-meta">
          <span class="play-perf-k">FPS</span>
          <strong class="play-perf-v">{{ Math.round(stats.fps || 0) }}</strong>
        </div>
        <svg class="play-perf-svg" viewBox="0 0 96 22" preserveAspectRatio="none" aria-hidden="true">
          <polyline class="play-perf-line is-fps" :points="fpsPoints" />
        </svg>
      </div>

      <div class="play-perf-spark-item">
        <div class="play-perf-spark-meta">
          <span class="play-perf-k">RTT</span>
          <strong class="play-perf-v">{{ (stats.rttMs || 0).toFixed(1) }}ms</strong>
        </div>
        <svg class="play-perf-svg" viewBox="0 0 96 22" preserveAspectRatio="none" aria-hidden="true">
          <polyline class="play-perf-line is-rtt" :points="rttPoints" />
        </svg>
      </div>

      <div class="play-perf-spark-item">
        <div class="play-perf-spark-meta">
          <span class="play-perf-k">DEC</span>
          <strong class="play-perf-v">{{ (stats.decodeMs || 0).toFixed(1) }}ms</strong>
        </div>
        <svg class="play-perf-svg" viewBox="0 0 96 22" preserveAspectRatio="none" aria-hidden="true">
          <polyline class="play-perf-line is-dec" :points="decPoints" />
        </svg>
      </div>
    </div>

    <!-- Objective Numeric Row (Graph Mode) -->
    <div v-if="effectiveMode === 'graph'" class="play-perf-summary">
      <span>{{ (stats.bitrateMbps || 0).toFixed(1) }}/{{ liveBitrateMbps }} Mbps{{ enableAbr ? ' ABR' : '' }}</span>
      <span>JB {{ (stats.jitterBufferMs || 0).toFixed(1) }}ms</span>
      <span>Loss {{ (stats.lossPct || 0).toFixed(1) }}%</span>
    </div>

    <!-- Full Objective Counters (Detail Mode) -->
    <div v-if="effectiveMode === 'detail'" class="play-perf-details">
      <div>Render: {{ stats.renderWidth }}×{{ stats.renderHeight }} ({{ windowSize.dpr }}× DPR, {{ webglActive ? 'WebGL2' : 'Native' }})</div>
      <div>Bitrate: {{ (stats.bitrateMbps || 0).toFixed(1) }} / {{ liveBitrateMbps }} Mbps {{ enableAbr ? '(ABR)' : '' }}</div>
      <div>Timing: RTT {{ (stats.rttMs || 0).toFixed(1) }} ms | Dec {{ (stats.decodeMs || 0).toFixed(1) }} ms | JB {{ (stats.jitterBufferMs || 0).toFixed(1) }} ms</div>
      <div>Packets: Loss {{ (stats.lossPct || 0).toFixed(1) }}% | Drop {{ stats.framesDropped }} | NACK {{ stats.nackCount }} | PLI {{ stats.pliCount }} | Frz {{ stats.freezeCount }}</div>
      <div v-if="stats.iceRoute">
        Route: {{ stats.iceRoute.toUpperCase() }} ({{ stats.localCandidateType || '?' }} ↔ {{ stats.remoteCandidateType || '?' }}<span v-if="stats.iceProtocol">, {{ stats.iceProtocol }}</span>)
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue';

const MAX_SAMPLES = 36;
const PERF_POS_STORAGE_KEY = 'mizar.play.perfPos.v1';
const MODE_ITEMS = [
  { id: 'compact', i18nKey: 'play.perf_mode_compact' },
  { id: 'graph', i18nKey: 'play.perf_mode_graph' },
  { id: 'detail', i18nKey: 'play.perf_mode_detail' },
];
const VALID_MODES = new Set(MODE_ITEMS.map((m) => m.id));

const props = defineProps({
  show: { type: Boolean, default: false },
  mode: { type: String, default: 'graph' },
  codecBadgeLabel: { type: String, default: '' },
  negotiated: { type: Object, default: null },
  stats: { type: Object, required: true },
  windowSize: { type: Object, required: true },
  webglActive: { type: Boolean, default: false },
  liveBitrateMbps: { type: Number, default: 20 },
  enableAbr: { type: Boolean, default: false },
});

const emit = defineEmits(['update:mode']);

const overlayRef = ref(null);
const dragging = ref(false);
const pos = reactive({ custom: false, x: 12, y: 56 });
let dragState = null;

const fpsHistory = ref([]);
const rttHistory = ref([]);
const decHistory = ref([]);

const effectiveMode = computed(() => (VALID_MODES.has(props.mode) ? props.mode : 'graph'));

const overlayStyle = computed(() => {
  if (!pos.custom) return {};
  return {
    left: `${pos.x}px`,
    top: `${pos.y}px`,
    right: 'auto',
    bottom: 'auto',
  };
});

function loadSavedPos() {
  try {
    const raw = localStorage.getItem(PERF_POS_STORAGE_KEY);
    if (!raw) return;
    const parsed = JSON.parse(raw);
    if (parsed && Number.isFinite(parsed.x) && Number.isFinite(parsed.y)) {
      pos.custom = true;
      pos.x = Math.round(parsed.x);
      pos.y = Math.round(parsed.y);
      clampPosToViewport();
    }
  } catch (_) {}
}

function savePos() {
  if (!pos.custom) return;
  try {
    localStorage.setItem(PERF_POS_STORAGE_KEY, JSON.stringify({ x: pos.x, y: pos.y }));
  } catch (_) {}
}

function clampPosToViewport() {
  if (!pos.custom || typeof window === 'undefined') return;
  const rect = overlayRef.value?.getBoundingClientRect();
  const w = rect?.width || 300;
  const h = rect?.height || 100;
  const maxX = Math.max(8, window.innerWidth - w - 8);
  const maxY = Math.max(8, window.innerHeight - h - 8);
  pos.x = Math.round(Math.min(maxX, Math.max(8, pos.x)));
  pos.y = Math.round(Math.min(maxY, Math.max(8, pos.y)));
}

function onDragPointerDown(e) {
  if (e.pointerType === 'mouse' && e.button !== 0) return;
  if (e.target instanceof Element && e.target.closest('button')) return;
  const el = overlayRef.value;
  if (!el) return;
  const rect = el.getBoundingClientRect();
  try {
    el.setPointerCapture?.(e.pointerId);
  } catch (_) {}
  dragState = {
    pointerId: e.pointerId,
    startX: e.clientX,
    startY: e.clientY,
    origX: rect.left,
    origY: rect.top,
    width: rect.width,
    height: rect.height,
    moved: false,
  };
}

function onDragPointerMove(e) {
  if (!dragState || dragState.pointerId !== e.pointerId) return;
  const dx = e.clientX - dragState.startX;
  const dy = e.clientY - dragState.startY;
  if (!dragState.moved && Math.hypot(dx, dy) < 4) return;
  dragState.moved = true;
  dragging.value = true;
  pos.custom = true;
  const maxX = Math.max(8, window.innerWidth - dragState.width - 8);
  const maxY = Math.max(8, window.innerHeight - dragState.height - 8);
  pos.x = Math.round(Math.min(maxX, Math.max(8, dragState.origX + dx)));
  pos.y = Math.round(Math.min(maxY, Math.max(8, dragState.origY + dy)));
}

function onDragPointerUp(e) {
  if (!dragState || dragState.pointerId !== e.pointerId) return;
  const moved = dragState.moved;
  dragState = null;
  dragging.value = false;
  if (moved) savePos();
}

function pushSample(arrRef, value) {
  const num = Number(value);
  const safe = Number.isFinite(num) && num >= 0 ? num : 0;
  const next = arrRef.value.length >= MAX_SAMPLES ? arrRef.value.slice(1) : [...arrRef.value];
  next.push(safe);
  arrRef.value = next;
}

watch(
  () => [props.show, props.stats?.fps, props.stats?.rttMs, props.stats?.decodeMs, props.stats?.bitrateMbps],
  ([visible]) => {
    if (!visible) return;
    pushSample(fpsHistory, props.stats?.fps);
    pushSample(rttHistory, props.stats?.rttMs);
    pushSample(decHistory, props.stats?.decodeMs);
  },
  { immediate: true }
);

watch(
  () => props.show,
  (visible) => {
    if (!visible) {
      fpsHistory.value = [];
      rttHistory.value = [];
      decHistory.value = [];
    } else if (pos.custom) {
      clampPosToViewport();
    }
  }
);

onMounted(() => {
  loadSavedPos();
  if (typeof window !== 'undefined') {
    window.addEventListener('resize', clampPosToViewport);
  }
});

onBeforeUnmount(() => {
  if (typeof window !== 'undefined') {
    window.removeEventListener('resize', clampPosToViewport);
  }
});

function buildPolyline(samples, { minFloor = 0, maxFloor = 10 } = {}) {
  if (!samples || samples.length === 0) return '0,20 96,20';
  const maxVal = Math.max(maxFloor, ...samples);
  const minVal = Math.min(minFloor, ...samples);
  const span = Math.max(0.001, maxVal - minVal);
  if (samples.length === 1) {
    const y = (20 - ((samples[0] - minVal) / span) * 18).toFixed(1);
    return `0,${y} 96,${y}`;
  }
  const stepX = 96 / (samples.length - 1);
  return samples
    .map((val, idx) => {
      const x = (idx * stepX).toFixed(1);
      const norm = (val - minVal) / span;
      const y = (20 - norm * 18).toFixed(1);
      return `${x},${y}`;
    })
    .join(' ');
}

const fpsPoints = computed(() => buildPolyline(fpsHistory.value, { minFloor: 0, maxFloor: 60 }));
const rttPoints = computed(() => buildPolyline(rttHistory.value, { minFloor: 0, maxFloor: 30 }));
const decPoints = computed(() => buildPolyline(decHistory.value, { minFloor: 0, maxFloor: 16 }));
</script>

<style scoped>
.play-perf-overlay {
  position: fixed;
  top: max(56px, calc(env(safe-area-inset-top) + 48px));
  left: max(12px, env(safe-area-inset-left));
  z-index: var(--play-z-perf);
  pointer-events: auto;
  touch-action: none;
  contain: layout style paint;
  padding: 8px 10px;
  border-radius: 10px;
  background: rgba(14, 17, 23, 0.9);
  border: 1px solid rgba(255, 255, 255, 0.14);
  box-shadow: 0 4px 14px rgba(0, 0, 0, 0.36);
  color: var(--play-text-secondary);
  font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
  font-size: 11px;
  line-height: 1.45;
  font-variant-numeric: tabular-nums;
  user-select: none;
  -webkit-user-select: none;
  cursor: grab;
}

.play-perf-dragging {
  cursor: grabbing;
  border-color: var(--play-accent-border);
}

.play-perf-mode-compact {
  padding: 5px 9px;
  border-radius: 999px;
}

.play-perf-mode-graph {
  width: min(312px, calc(100vw - 24px));
}

.play-perf-mode-detail {
  width: min(380px, calc(100vw - 24px));
}

.play-perf-head {
  display: flex;
  align-items: center;
  gap: 6px;
}

.play-perf-codec {
  color: var(--play-text);
  font-size: 11px;
  letter-spacing: 0.02em;
}

.play-perf-res,
.play-perf-inline-metrics {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  color: var(--play-text-secondary);
  white-space: nowrap;
}

.play-perf-mode-tabs {
  margin-left: auto;
  display: inline-flex;
  align-items: center;
  gap: 2px;
  padding: 2px;
  border-radius: 7px;
  background: rgba(255, 255, 255, 0.05);
}

.play-perf-tab {
  padding: 1px 6px;
  border: none;
  border-radius: 5px;
  background: transparent;
  color: var(--play-text-muted);
  font-family: inherit;
  font-size: 10px;
  cursor: pointer;
}

.play-perf-tab:hover {
  color: var(--play-text);
}

.play-perf-tab.active {
  background: rgba(255, 255, 255, 0.14);
  color: var(--play-text);
  font-weight: 600;
}

.play-perf-sparks {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 6px;
  margin-top: 7px;
}

.play-perf-spark-item {
  display: flex;
  flex-direction: column;
  gap: 3px;
  padding: 5px 6px;
  border-radius: 7px;
  background: rgba(255, 255, 255, 0.04);
  border: 1px solid rgba(255, 255, 255, 0.06);
}

.play-perf-spark-meta {
  display: flex;
  align-items: baseline;
  justify-content: space-between;
  gap: 4px;
}

.play-perf-k {
  font-size: 9px;
  color: var(--play-text-muted);
}

.play-perf-v {
  font-size: 11px;
  color: var(--play-text);
}

.play-perf-svg {
  width: 100%;
  height: 20px;
  display: block;
}

.play-perf-line {
  fill: none;
  stroke-width: 1.5;
  stroke-linecap: round;
  stroke-linejoin: round;
}

.play-perf-line.is-fps {
  stroke: #34d399;
}

.play-perf-line.is-rtt {
  stroke: #38bdf8;
}

.play-perf-line.is-dec {
  stroke: #c084fc;
}

.play-perf-summary {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 6px;
  padding-top: 5px;
  border-top: 1px solid rgba(255, 255, 255, 0.08);
  font-size: 10.5px;
  color: var(--play-text-secondary);
}

.play-perf-details {
  margin-top: 7px;
  padding-top: 6px;
  border-top: 1px solid rgba(255, 255, 255, 0.08);
  display: flex;
  flex-direction: column;
  gap: 2px;
}
</style>
