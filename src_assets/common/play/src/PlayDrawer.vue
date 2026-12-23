<template>
  <Transition name="play-drawer-slide">
    <aside
      v-if="open"
      ref="rootRef"
      data-play-ui-surface="drawer"
      v-bind="$attrs"
      class="play-shell-drawer"
      :class="[
        `play-shell-drawer-${size}`,
        `play-shell-drawer-side-${preferredSide === 'left' ? 'left' : 'right'}`,
        {
          'play-shell-drawer-pre': !streaming,
          'play-shell-drawer-sheet-dragging': sheetDragging || floatingDragging,
        },
        drawerClass,
      ]"
      :style="drawerPositionStyle"
      role="dialog"
      tabindex="-1"
      :aria-label="title || undefined"
      @mousedown="onMouseDown"
      @keydown.stop
      @keyup.stop
    >
      <div
        class="play-shell-drawer-sheet-handle"
        role="presentation"
        @pointerdown.stop="onSheetHandlePointerDown"
      >
        <span class="play-shell-drawer-sheet-pill"></span>
      </div>

      <header
        class="play-shell-drawer-header"
        @pointerdown="onHeaderPointerDown"
      >
        <div class="play-shell-drawer-title">
          <slot name="icon" />
          <slot name="title">
            <span class="play-shell-drawer-title-text">{{ title }}</span>
          </slot>
        </div>
        <div class="play-shell-drawer-actions">
          <slot name="header-actions" />
          <button
            type="button"
            class="play-ui-icon-btn"
            :title="closeTitle || $t('play.close')"
            :aria-label="closeTitle || $t('play.close')"
            @click="emit('close')"
          >
            <X :size="15" />
          </button>
        </div>
      </header>

      <div v-if="$slots.subheader" class="play-shell-drawer-subheader">
        <slot name="subheader" />
      </div>

      <div
        class="play-shell-drawer-body play-ui-scroll"
        :class="[{ 'play-shell-drawer-body-padded': bodyPadding }, bodyClass]"
      >
        <slot />
      </div>

      <footer v-if="$slots.footer" class="play-shell-drawer-footer">
        <slot name="footer" />
      </footer>

      <slot name="overlay" />
    </aside>
  </Transition>
</template>

<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue';
import { X } from 'lucide-vue-next';
import { useEscapeKey } from './use_escape_stack.js';

defineOptions({
  inheritAttrs: false,
});

const props = defineProps({
  open: {
    type: Boolean,
    default: false,
  },
  title: {
    type: String,
    default: '',
  },
  streaming: {
    type: Boolean,
    default: true,
  },
  size: {
    type: String,
    default: 'md',
    validator: (v) => ['sm', 'md', 'lg'].includes(String(v)),
  },
  preferredSide: {
    type: String,
    default: 'right',
    validator: (v) => ['left', 'right'].includes(String(v)),
  },
  closeTitle: {
    type: String,
    default: '',
  },
  bodyPadding: {
    type: Boolean,
    default: true,
  },
  bodyClass: {
    type: [String, Object, Array],
    default: '',
  },
  drawerClass: {
    type: [String, Object, Array],
    default: '',
  },
});

const emit = defineEmits(['close']);
const rootRef = ref(null);
const sheetDragging = ref(false);
const sheetDragY = ref(0);
let sheetDragSession = null;

const floatingDragging = ref(false);
const floatingPos = ref(null); // { x, y } in px once user drags the window
let floatingDragSession = null;

const drawerPositionStyle = computed(() => {
  if (sheetDragging.value || sheetDragY.value > 0) {
    return {
      transform: `translateY(${Math.max(0, Math.round(sheetDragY.value))}px)`,
    };
  }
  if (floatingPos.value) {
    return {
      left: `${floatingPos.value.x}px`,
      top: `${floatingPos.value.y}px`,
      right: 'auto',
      bottom: 'auto',
    };
  }
  return null;
});

function detachFloatingDragListeners() {
  window.removeEventListener('pointermove', onFloatingPointerMove);
  window.removeEventListener('pointerup', onFloatingPointerUp);
  window.removeEventListener('pointercancel', onFloatingPointerUp);
}

function startFloatingDrag(e) {
  if (floatingDragSession || !rootRef.value) return;
  if (e.pointerType === 'mouse' && e.button !== 0) return;
  const rect = rootRef.value.getBoundingClientRect();
  e.preventDefault();
  floatingDragSession = {
    pointerId: e.pointerId,
    startX: e.clientX,
    startY: e.clientY,
    origX: rect.left,
    origY: rect.top,
    width: rect.width,
    height: rect.height,
    moved: false,
  };
  window.addEventListener('pointermove', onFloatingPointerMove);
  window.addEventListener('pointerup', onFloatingPointerUp);
  window.addEventListener('pointercancel', onFloatingPointerUp);
}

function onFloatingPointerMove(e) {
  if (!floatingDragSession || floatingDragSession.pointerId !== e.pointerId) return;
  const dx = e.clientX - floatingDragSession.startX;
  const dy = e.clientY - floatingDragSession.startY;
  if (!floatingDragSession.moved && Math.hypot(dx, dy) < 4) return;
  floatingDragSession.moved = true;
  floatingDragging.value = true;
  const maxX = Math.max(8, window.innerWidth - floatingDragSession.width - 8);
  const maxY = Math.max(8, window.innerHeight - Math.min(floatingDragSession.height, window.innerHeight - 16) - 8);
  floatingPos.value = {
    x: Math.round(Math.min(maxX, Math.max(8, floatingDragSession.origX + dx))),
    y: Math.round(Math.min(maxY, Math.max(8, floatingDragSession.origY + dy))),
  };
}

function onFloatingPointerUp(e) {
  if (!floatingDragSession || floatingDragSession.pointerId !== e.pointerId) return;
  floatingDragSession = null;
  floatingDragging.value = false;
  detachFloatingDragListeners();
}

function isPortraitBottomSheet() {
  if (typeof window === 'undefined' || !window.matchMedia) return false;
  return window.matchMedia('(max-width: 640px) and (orientation: portrait)').matches;
}

function detachSheetDragListeners() {
  window.removeEventListener('pointermove', onSheetPointerMove);
  window.removeEventListener('pointerup', onSheetPointerUp);
  window.removeEventListener('pointercancel', onSheetPointerUp);
}

function startSheetDrag(e) {
  if (sheetDragSession) return;
  if (e.pointerType === 'mouse' && e.button !== 0) return;
  e.preventDefault();
  sheetDragSession = {
    pointerId: e.pointerId,
    startY: e.clientY,
    lastY: e.clientY,
    lastTime: performance.now(),
    velocityY: 0,
  };
  sheetDragging.value = true;
  sheetDragY.value = 0;
  window.addEventListener('pointermove', onSheetPointerMove);
  window.addEventListener('pointerup', onSheetPointerUp);
  window.addEventListener('pointercancel', onSheetPointerUp);
}

function onSheetHandlePointerDown(e) {
  if (!isPortraitBottomSheet()) return;
  startSheetDrag(e);
}

function onHeaderPointerDown(e) {
  if (e.target instanceof Element && e.target.closest('button, input, select, textarea, a')) {
    return;
  }
  e.stopPropagation();
  if (isPortraitBottomSheet()) {
    startSheetDrag(e);
    return;
  }
  startFloatingDrag(e);
}

function onSheetPointerMove(e) {
  if (!sheetDragSession || sheetDragSession.pointerId !== e.pointerId) return;
  const now = performance.now();
  const dt = Math.max(1, now - sheetDragSession.lastTime);
  const dy = Math.max(0, e.clientY - sheetDragSession.startY);
  sheetDragSession.velocityY = (e.clientY - sheetDragSession.lastY) / dt;
  sheetDragSession.lastY = e.clientY;
  sheetDragSession.lastTime = now;
  sheetDragY.value = dy;
}

function onSheetPointerUp(e) {
  if (!sheetDragSession || sheetDragSession.pointerId !== e.pointerId) return;
  const session = sheetDragSession;
  const dy = sheetDragY.value;
  sheetDragSession = null;
  detachSheetDragListeners();
  sheetDragging.value = false;
  sheetDragY.value = 0;

  if (e.type !== 'pointercancel' && (dy >= 76 || (dy >= 34 && session.velocityY >= 0.45))) {
    emit('close');
  }
}

function onMouseDown(e) {
  e.stopPropagation();
  if (e.target instanceof Element && e.target.closest('button')) {
    e.preventDefault();
  }
}

useEscapeKey(
  () => props.open,
  () => {
    emit('close');
  }
);

watch(
  () => props.open,
  (isOpen) => {
    if (!isOpen) {
      detachSheetDragListeners();
      detachFloatingDragListeners();
      sheetDragSession = null;
      sheetDragging.value = false;
      sheetDragY.value = 0;
      floatingDragSession = null;
      floatingDragging.value = false;
      floatingPos.value = null;
    }
  }
);

watch(
  () => props.preferredSide,
  () => {
    if (!floatingDragging.value) {
      floatingPos.value = null;
    }
  }
);

onBeforeUnmount(() => {
  detachSheetDragListeners();
  detachFloatingDragListeners();
  sheetDragSession = null;
  floatingDragSession = null;
});

function containsNode(node) {
  return Boolean(rootRef.value && node instanceof Node && rootRef.value.contains(node));
}

function getEl() {
  return rootRef.value;
}

defineExpose({
  containsNode,
  getEl,
});
</script>

<style scoped>
.play-shell-drawer {
  position: fixed;
  top: max(56px, calc(env(safe-area-inset-top) + 48px));
  right: max(12px, env(safe-area-inset-right));
  bottom: auto;
  max-height: min(74vh, calc(100dvh - 76px));
  width: var(--play-drawer-width-md);
  z-index: var(--play-z-drawer);
  pointer-events: auto;
  contain: layout style;
  display: flex;
  flex-direction: column;
  border-radius: var(--play-radius-drawer);
  background: rgba(16, 19, 27, 0.94);
  border: 1px solid var(--play-border-strong);
  color: var(--play-text);
  box-shadow: var(--play-shadow-drawer);
  cursor: default;
  overflow: hidden;
  user-select: none;
}

.play-shell-drawer-side-left {
  left: max(12px, env(safe-area-inset-left));
  right: auto;
}

.play-shell-drawer-sm {
  width: var(--play-drawer-width-sm);
}

.play-shell-drawer-md {
  width: var(--play-drawer-width-md);
}

.play-shell-drawer-lg {
  width: var(--play-drawer-width-lg);
}

.play-shell-drawer-pre {
  top: max(72px, calc(env(safe-area-inset-top) + 64px));
}

.play-shell-drawer-sheet-dragging {
  transition: none !important;
}

.play-shell-drawer-sheet-handle {
  display: none;
  align-items: center;
  justify-content: center;
  padding: 9px 0 4px;
  flex-shrink: 0;
  touch-action: none;
  cursor: grab;
}

.play-shell-drawer-sheet-pill {
  width: 38px;
  height: 4px;
  border-radius: 999px;
  background: rgba(255, 255, 255, 0.28);
}

.play-shell-drawer-header {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding: 9px 12px;
  border-bottom: 1px solid var(--play-border);
  flex-shrink: 0;
  cursor: grab;
  touch-action: none;
}

.play-shell-drawer-sheet-dragging .play-shell-drawer-header {
  cursor: grabbing;
}

.play-shell-drawer-subheader {
  flex-shrink: 0;
  border-bottom: 1px solid var(--play-border);
}

.play-shell-drawer-title {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  min-width: 0;
  font-size: 13px;
  font-weight: 600;
  color: var(--play-text);
}

.play-shell-drawer-title-text {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.play-shell-drawer-actions {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  flex-shrink: 0;
}

.play-shell-drawer-body {
  flex: 1;
  min-height: 0;
  overflow-y: auto;
  display: flex;
  flex-direction: column;
  font-size: 12px;
}

.play-shell-drawer-body-padded {
  padding: 10px 12px 14px;
  gap: 12px;
}

.play-shell-drawer-footer {
  flex-shrink: 0;
  padding: 7px 12px;
  border-top: 1px solid var(--play-border-subtle);
  font-size: 11px;
  color: var(--play-text-muted);
}

/* Mobile portrait: sleek Bottom Sheet with swipe-down handle */
@media (max-width: 640px) and (orientation: portrait) {
  .play-shell-drawer,
  .play-shell-drawer-sm,
  .play-shell-drawer-md,
  .play-shell-drawer-lg,
  .play-shell-drawer-pre {
    top: auto;
    left: 0;
    right: 0;
    bottom: 0;
    width: 100%;
    max-height: 76dvh;
    border-radius: 18px 18px 0 0;
    border-left: none;
    border-right: none;
    border-bottom: none;
    padding-bottom: env(safe-area-inset-bottom);
  }

  .play-shell-drawer-sheet-handle {
    display: flex;
  }

  .play-shell-drawer-header {
    padding: 4px 14px 9px;
    touch-action: none;
  }

  .play-shell-drawer-body-padded {
    padding: 10px 14px 16px;
    gap: 12px;
  }
}

/* Mobile landscape: compact chrome so sliders & chips fit with minimal scrolling */
@media (max-height: 500px) {
  .play-shell-drawer,
  .play-shell-drawer-pre {
    top: max(40px, calc(env(safe-area-inset-top) + 34px));
    right: max(8px, env(safe-area-inset-right));
    bottom: max(6px, env(safe-area-inset-bottom));
  }

  .play-shell-drawer-header {
    padding: 6px 10px;
  }

  .play-shell-drawer-title {
    font-size: 12px;
  }

  .play-shell-drawer-body-padded {
    padding: 6px 10px 10px;
    gap: 8px;
  }

  .play-shell-drawer-footer {
    padding: 4px 10px;
  }
}
</style>
