<template>
  <div
    v-if="visible || Boolean(activeSwitcher)"
    ref="rootRef"
    class="cb-layer"
    :class="{ 'cb-layer-idle-dim': isIdleDimmed && !editing && !hasAnyOpenDock }"
    @mousedown="onLayerMouseDown"
    @contextmenu.prevent
  >
    <template v-if="visible">
      <!-- Edit Mode Backdrop Grid -->
      <div
        v-if="editing"
        class="cb-edit-backdrop"
        @pointerdown.stop="onBackdropPointerDown"
      ></div>

      <!-- Alignment Guide Lines -->
      <div
        v-if="editing && guideX !== null"
        class="cb-guide cb-guide-v"
        :style="{ left: `${guideX}%` }"
      ></div>
      <div
        v-if="editing && guideY !== null"
        class="cb-guide cb-guide-h"
        :style="{ top: `${guideY}%` }"
      ></div>

      <!-- Unified On-Screen Buttons: Outside pinned buttons + unfolded dock buttons (ALL freely draggable & resizable!) -->
      <template v-if="editing || !state.collapsed">
        <button
          v-for="btn in visibleCanvasButtons"
          :key="btn.id"
          type="button"
          class="cb-btn"
          :class="[
            `cb-shape-${btn.shape}`,
            `cb-tone-${btn.tone}`,
            {
              'cb-btn-in-dock': Boolean(btn.dockId),
              'cb-btn-pressed': !editing && pressedIds.has(btn.id),
              'cb-btn-toggled': !editing && isButtonActiveVisual(btn),
              'cb-btn-autotap': !editing && autoTapTimers.has(btn.id),
              'cb-btn-runtime-movable': !editing && !btn.locked,
              'cb-btn-editing': editing,
              'cb-btn-selected': editing && selectedIds.has(btn.id),
              'cb-btn-locked': btn.locked,
              'cb-btn-dragging': (editing && dragState?.activeIds?.has(btn.id)) || (!editing && runtimeDraggingIds.has(btn.id)),
              'cb-btn-right-holding': rightHoldingBtnId === btn.id,
            },
          ]"
          :style="buttonStyle(btn)"
          @contextmenu.prevent.stop
          @mousemove.stop
          @pointerenter="wakeFromIdleDim"
          @pointerdown.stop="onButtonPointerDown(btn, $event)"
          @pointermove.stop="onButtonPointerMove(btn, $event)"
          @pointerup.stop="onButtonPointerUp(btn, $event)"
          @pointercancel.stop="onButtonPointerUp(btn, $event)"
          @lostpointercapture="onButtonLostCapture(btn, $event)"
          @click.stop="onButtonClick(btn)"
          @dblclick.stop="onButtonDblClick(btn)"
        >
          <span class="cb-btn-label">{{ btn.label }}</span>

          <!-- Runtime trigger indicator dots -->
          <span
            v-if="!editing && (btn.trigger === 'toggle' || btn.trigger === 'autotap' || btn.trigger === 'switcher')"
            class="cb-dot-toggle"
            :class="{
              active: toggledIds.has(btn.id) || autoTapTimers.has(btn.id) || activeSwitcher?.id === btn.id,
              autotap: btn.trigger === 'autotap',
            }"
          ></span>

          <!-- Edit mode badges: fixed vs free-move -->
          <span v-if="editing && btn.locked" class="cb-badge-lock" :title="$t('play.custom_locked')">
            <Lock :size="9" />
          </span>
          <span v-else-if="editing && !btn.locked" class="cb-badge-move" :title="$t('play.custom_free_move')">
            <Move :size="9" />
          </span>

          <!-- Corner resize handle for single selected button in Edit Mode -->
          <span
            v-if="editing && singleSelectedButton?.id === btn.id"
            class="cb-resize-handle"
            :title="$t('play.custom_resize_hint')"
            @pointerdown.prevent.stop="onResizePointerDown(btn, $event)"
            @pointermove.stop="onResizePointerMove($event)"
            @pointerup.prevent.stop="onResizePointerUp($event)"
            @pointercancel.prevent.stop="onResizePointerUp($event)"
          ></span>
        </button>
      </template>

      <!-- Multiple Independently Draggable Minimal Icon-Only Collapsible Dock Handles -->
      <template v-if="editing || !state.collapsed">
        <template v-for="dock in activeDocks" :key="dock.id">
          <button
            v-if="editing || getDockButtons(dock.id).length > 0"
            type="button"
            data-play-ui-surface="custom-buttons-fab"
            :data-dock-handle-id="dock.id"
            class="cb-dock-handle"
            :class="[
              `cb-dock-edge-${resolveDockEdge(dock)}`,
              {
                'cb-dock-handle-open': isDockOpen(dock.id),
                'cb-dock-handle-dragging': draggingDockId === dock.id,
                'cb-dock-handle-editing': editing,
                'cb-dock-drop-target': dropTargetDockId === dock.id,
              },
            ]"
            :style="dockHandleStyle(dock)"
            :title="dock.label ? `${dock.label} · ${$t('play.custom_dock_handle_hint')}` : $t('play.custom_dock_handle_hint')"
            :aria-label="dock.label || $t('play.custom_drawer_preview')"
            @pointerenter="wakeFromIdleDim"
            @contextmenu.prevent.stop="openDockContextMenu(dock, $event)"
            @pointerdown.prevent.stop="onDockHandlePointerDown(dock, $event)"
            @pointermove.stop="onDockHandlePointerMove(dock, $event)"
            @pointerup.prevent.stop="onDockHandlePointerUp(dock, $event)"
            @pointercancel.prevent.stop="onDockHandlePointerCancel(dock, $event)"
          >
            <ChevronRight
              v-if="(resolveDockEdge(dock) === 'right' && isDockOpen(dock.id)) || (resolveDockEdge(dock) !== 'right' && !isDockOpen(dock.id))"
              :size="14"
            />
            <ChevronLeft v-else :size="14" />
          </button>
        </template>
      </template>

      <!-- Lightweight Dock Context Micro-Menu (only shown on right-click / long-press of a dock handle) -->
      <div
        v-if="dockContextMenu"
        data-play-ui-surface="custom-buttons-drawer"
        class="cb-dock-menu"
        :style="{ left: `${dockContextMenu.x}px`, top: `${dockContextMenu.y}px` }"
        @pointerdown.stop
        @click.stop
      >
        <button
          type="button"
          class="cb-dock-menu-item"
          @click="toggleDockAutoCollapse(dockContextMenu.dock.id); dockContextMenu = null"
        >
          <Pin v-if="!dockContextMenu.dock.autoCollapse" :size="12" />
          <PinOff v-else :size="12" />
          <span>{{ dockContextMenu.dock.autoCollapse ? $t('play.custom_drawer_pin_hint') : $t('play.custom_drawer_unpin_hint') }}</span>
        </button>
        <button
          type="button"
          class="cb-dock-menu-item"
          @click="dockContextMenu = null; emit('update:editing', true)"
        >
          <Pencil :size="12" />
          <span>{{ $t('play.custom_buttons_edit') }}</span>
        </button>
      </div>

      <!-- Fallback Restore Pill when all buttons are explicitly collapsed or profile has no docks -->
      <button
        v-if="!editing && (state.collapsed || (activeDocks.length === 0 && state.showFloatingBall))"
        type="button"
        data-play-ui-surface="custom-buttons-fab"
        class="cb-dock-handle cb-dock-edge-right"
        :class="{ 'cb-dock-handle-open': state.collapsed }"
        :style="{ top: '34%' }"
        :title="$t('play.custom_side_restore_hint')"
        @pointerenter="wakeFromIdleDim"
        @click.stop="state.collapsed = !state.collapsed"
      >
        <Layers :size="13" />
        <span class="cb-dock-count">{{ activeButtons.length }}</span>
      </button>

      <!-- Lazy-Loaded Editor Shell (mounted ONLY in edit mode) -->
      <CustomButtonsEditor
        v-if="editing"
        :state="state"
        :profiles="visibleProfiles"
        :active-profile="activeProfile"
        :host-platform="hostPlatform"
        :drawer-open="editorDrawerOpen"
        v-model:drawer-tab="editorDrawerTab"
        v-model:inspector-tab="inspectorTab"
        :transfer-modal="transferModal"
        :multi-select-mode="multiSelectMode"
        :all-buttons-locked="allButtonsLocked"
        :can-undo="undoStack.length > 0"
        :can-redo="redoStack.length > 0"
        :selected-count="selectedIds.size"
        :single-selected-button="singleSelectedButton"
        :single-selected-geometry="singleSelectedGeometry"
        :opened-via-quick-right-hold="openedViaQuickRightHold"
        :active-orientation="activeOrientation"
        :is-orientation-preview="isOrientationPreview"
        :has-buttons="activeButtons.length > 0"
        @open-drawer-tab="openEditorTab"
        @close-drawer="closeEditorDrawer"
        @select-profile="selectProfile"
        @toggle-edit-orientation="toggleEditOrientation"
        @auto-arrange-orientation="autoArrangeActiveOrientation"
        @copy-other-orientation="copyFromOtherOrientation"
        @undo="undo"
        @redo="redo"
        @toggle-multi-select="toggleMultiSelectMode"
        @toggle-snap-grid="toggleSnapToGrid"
        @toggle-lock-all="toggleLockAll"
        @open-transfer="openTransferModal"
        @close-transfer="transferModal.open = false"
        @apply-import="onApplyImport"
        @update:global-opacity="(v) => (state.globalOpacity = v)"
        @prepare-control-undo="prepareControlUndo"
        @commit-control-undo="commitControlUndoIfPending"
        @clear-control-undo="clearPendingControlUndo"
        @cancel-editing="cancelEditing"
        @finish-editing="finishEditing"
        @cycle-trigger-mode="cycleTriggerMode"
        @toggle-selected-lock="toggleSelectedLock"
        @assign-selected-dock="assignSelectedToDock"
        @create-dock="createNewDock"
        @rename-dock="renameDockById"
        @delete-dock="deleteDockById"
        @toggle-dock-autocollapse="toggleDockAutoCollapse"
        @toggle-idle-dim="toggleIdleDim"
        @duplicate-selected="duplicateSelectedButtons"
        @delete-selected="deleteSelectedButtons"
        @align-selected="alignSelected"
        @distribute-selected="distributeSelected"
        @match-size-selected="matchSizeSelected"
        @set-batch-lock="setBatchLock"
        @clear-selection="clearSelection"
        @update-geometry="updateSelectedGeometry"
        @set-sync-orientation-size="setSelectedSyncOrientationSize"
        @cancel-inspector="cancelInspector"
        @confirm-inspector="confirmInspector"
        @push-undo="pushProfileUndoSnapshot()"
        @nudge="nudgeSelected"
        @move-layer="moveButtonLayer"
        @add-blank="addBlankCustomButton"
        @add-template="addButtonFromTemplate"
        @create-blank-profile="createBlankProfile"
        @save-current-as-profile="saveCurrentAsNewProfile"
        @rename-profile="commitProfileRename"
        @duplicate-profile="duplicateProfileById"
        @delete-profile="deleteProfileById"
        @toggle-show-floating-ball="toggleShowFloatingBall"
        @reset-presets="resetPresets"
        @toast="(msg) => emit('toast', msg)"
      />
    </template>

    <!-- Active Hold-Modifier Switcher Micro-Bar (Alt+Tab / ⌘Tab) -->
    <div
      v-if="!editing && isStreaming && activeSwitcher"
      ref="switcherBarRef"
      data-play-ui-surface="custom-buttons-switcher"
      class="cb-switcher-bar"
      :class="[
        `cb-switcher-side-${switcherPlacement.side}`,
        { 'cb-switcher-compact': Boolean(switcherAnchorButton) },
      ]"
      :style="switcherBarStyle"
      role="toolbar"
      :aria-label="activeSwitcher.label || 'Switcher'"
      @mousemove.stop
      @pointermove.stop
      @mousedown.prevent.stop
      @mouseup.stop
      @pointerdown.stop
      @pointerup.stop
      @click.stop
    >
      <span v-if="!switcherAnchorButton" class="cb-switcher-badge">
        <span class="cb-switcher-dot"></span>
        <span>{{ activeSwitcher.label || 'Alt+Tab' }}</span>
      </span>
      <button
        type="button"
        class="cb-sw-btn"
        :title="$t('play.custom_switcher_prev')"
        @pointerdown.prevent.stop="onSwitcherStep(-1)"
      >
        <ChevronLeft :size="15" />
      </button>
      <button
        v-if="!switcherAnchorButton"
        type="button"
        class="cb-sw-btn"
        :title="$t('play.custom_switcher_next')"
        @pointerdown.prevent.stop="onSwitcherStep(1)"
      >
        <ChevronRight :size="15" />
      </button>
      <button
        type="button"
        class="cb-sw-btn cb-sw-btn-confirm"
        :class="{ 'cb-sw-btn-icon-only': Boolean(switcherAnchorButton) }"
        :title="$t('play.custom_switcher_confirm')"
        @pointerdown.prevent.stop="onSwitcherConfirm"
      >
        <Check :size="15" />
        <span v-if="!switcherAnchorButton">{{ $t('play.custom_switcher_confirm') }}</span>
      </button>
      <button
        type="button"
        class="cb-sw-btn cb-sw-btn-cancel"
        :title="$t('play.custom_switcher_cancel')"
        @pointerdown.prevent.stop="onSwitcherCancel"
      >
        <X :size="14" />
      </button>
    </div>
  </div>
</template>

<script setup>
import { computed, defineAsyncComponent, onBeforeUnmount, reactive, ref, toRaw, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import {
  Check,
  ChevronLeft,
  ChevronRight,
  Layers,
  Lock,
  Move,
  Pencil,
  Pin,
  PinOff,
  X,
} from 'lucide-vue-next';
import './custom_buttons_ui.css';
import {
  BUILTIN_PRESETS_VERSION,
  MAX_DOCKS_PER_PROFILE,
  createBuiltinProfiles,
  createButtonId,
  createDockId,
  createNewButton,
  createProfileId,
  getRecommendedProfileId,
  getVisibleProfilesForPlatform,
  isBuiltinProfileMismatchedForHost,
  sanitizeButton,
  sanitizeDock,
  sanitizeProfile,
} from './custom_buttons.js';
import {
  adjustTemplateForPlatform,
  applyDragDeltaToPositions,
  applyOrientationLayoutToButton,
  autoArrangeButtonsForOrientation,
  computeAlignedPositions,
  computeButtonAnchor as computeButtonAnchorGeometry,
  computeButtonStyle,
  computeDistributedPositions,
  computeDraggedButtonPosition,
  computeDraggedDockPosition,
  computeDuplicateOffsetPosition,
  computeMatchedSizes,
  computeNewButtonPlacement,
  computeNudgedPositions,
  computePanelInlineStyle,
  computeResizedDimensions,
  computeSnapDragDeltas,
  computeSwitcherBarPlacement,
  getNextTriggerMode,
  getOppositeOrientation,
  getViewportOrientation,
  groupProfileButtonsByDock,
  resolveButtonGeometryForOrientation,
  resolveDockVisualEdge,
  resolveNonOverlappingLayout,
  setButtonSyncOrientationSize,
} from './custom_buttons_layout.js';
import { createCustomButtonsRuntime } from './custom_buttons_runtime.js';
import { useEscapeKey } from './use_escape_stack.js';

const CustomButtonsEditor = defineAsyncComponent(() => import('./CustomButtonsEditor.vue'));

const MAX_UNDO_HISTORY = 40;
const RIGHT_HOLD_EDIT_MS = 380;

const props = defineProps({
  session: { type: Object, default: null },
  state: { type: Object, required: true },
  openDockIds: { type: Object, default: null },
  editing: { type: Boolean, default: false },
  visible: { type: Boolean, default: false },
  isStreaming: { type: Boolean, default: false },
  softKeyboardOpen: { type: Boolean, default: false },
  keyboardLiftY: { type: Number, default: 0 },
  hostPlatform: { type: String, default: '' },
  viewportSize: { type: Object, default: null },
});

const emit = defineEmits(['update:editing', 'client-action', 'update-kb-anchor', 'toast']);
const { t } = useI18n();

const measuredViewport = reactive({
  width: typeof window !== 'undefined' ? window.innerWidth || 1280 : 1280,
  height: typeof window !== 'undefined' ? window.innerHeight || 720 : 720,
  visualHeight:
    typeof window !== 'undefined' ? window.visualViewport?.height || window.innerHeight || 720 : 720,
});

function updateMeasuredViewport() {
  if (typeof window === 'undefined') return;
  measuredViewport.width = window.innerWidth || 1280;
  measuredViewport.height = window.innerHeight || 720;
  measuredViewport.visualHeight = window.visualViewport?.height || window.innerHeight || 720;
}

const effectiveViewport = computed(() => {
  const pw = Number(props.viewportSize?.width);
  const ph = Number(props.viewportSize?.height);
  if (Number.isFinite(pw) && Number.isFinite(ph) && pw > 0 && ph > 0) {
    return { width: pw, height: ph };
  }
  return { width: measuredViewport.width, height: measuredViewport.height };
});

const detectedOrientation = computed(() =>
  getViewportOrientation(effectiveViewport.value.width, effectiveViewport.value.height)
);
const editOrientationOverride = ref(null);

watch(detectedOrientation, () => {
  editOrientationOverride.value = null;
});

const activeOrientation = computed(() =>
  props.editing && editOrientationOverride.value ? editOrientationOverride.value : detectedOrientation.value
);

const isOrientationPreview = computed(() =>
  Boolean(props.editing && editOrientationOverride.value && editOrientationOverride.value !== detectedOrientation.value)
);

const layoutViewport = computed(() => {
  const vw = effectiveViewport.value.width;
  const vh = effectiveViewport.value.height;
  if (!isOrientationPreview.value) {
    return { width: vw, height: vh };
  }
  return activeOrientation.value === 'portrait'
    ? { width: Math.min(vw, vh), height: Math.max(vw, vh) }
    : { width: Math.max(vw, vh), height: Math.min(vw, vh) };
});

function orientationDisplayName(orient) {
  return orient === 'portrait' ? t('play.custom_orient_portrait') : t('play.custom_orient_landscape');
}

const rootRef = ref(null);
const selectedIds = reactive(new Set());
const multiSelectMode = ref(false);
const editorDrawerOpen = ref(false);
const editorDrawerTab = ref('palette'); // 'inspector' | 'palette' | 'profiles'
const inspectorTab = ref('action');
const guideX = ref(null);
const guideY = ref(null);
const rightHoldingBtnId = ref(null);
const openedViaQuickRightHold = ref(false);

let rightHoldState = null;
let pendingInspectBtnId = null;
let pendingOpenAction = null; // { kind: 'profiles' } | { kind: 'transfer', mode }

const undoStack = ref([]);
const redoStack = ref([]);
let editSessionBaseline = null;
let inspectorSession = null;
let pendingControlUndoSnapshot = null;

const transferModal = reactive({
  open: false,
  mode: 'export',
  targetId: null,
});

// Runtime active state
const pressedIds = reactive(new Set());
const toggledIds = reactive(new Set());
const autoTapTimers = reactive(new Map());
const runtimeDrags = new Map();
const runtimeDraggingIds = reactive(new Set());
let suppressClickBtnId = null;
let suppressClickTimer = null;

// Edit drag & resize state
const dragState = ref(null);
let resizeState = null;

// Multi-dock drag / long-press, drop-target & idle-dim state (isolated from persisted state)
const localOpenDockIds = reactive(new Set());
const effectiveOpenDockIds = computed(() => props.openDockIds || localOpenDockIds);
let dockDrag = null;
let dockLongPressTimer = null;
let drawerAutoCollapseTimer = null;
let idleDimTimer = null;
const draggingDockId = ref(null);
const dropTargetDockId = ref(null);
const dockContextMenu = ref(null);
const isIdleDimmed = ref(false);

function isDockOpen(dockId) {
  return Boolean(dockId && effectiveOpenDockIds.value.has(dockId));
}

function setDockOpen(dockId, open) {
  if (!dockId) return;
  if (open) effectiveOpenDockIds.value.add(dockId);
  else effectiveOpenDockIds.value.delete(dockId);
}

function toggleDockOpen(dockId) {
  setDockOpen(dockId, !isDockOpen(dockId));
}

function findDockHandleAtPoint(clientX, clientY) {
  if (typeof document === 'undefined' || !rootRef.value) return null;
  const handles = rootRef.value.querySelectorAll('[data-dock-handle-id]');
  for (const el of handles) {
    const r = el.getBoundingClientRect();
    if (clientX >= r.left - 12 && clientX <= r.right + 12 && clientY >= r.top - 12 && clientY <= r.bottom + 12) {
      return el.getAttribute('data-dock-handle-id');
    }
  }
  return null;
}

function openDockContextMenu(dock, e) {
  const vw = effectiveViewport.value.width || 1280;
  const vh = effectiveViewport.value.height || 720;
  const x = Math.round(Math.min(vw - 170, Math.max(10, e.clientX - 70)));
  const y = Math.round(Math.min(vh - 90, Math.max(10, e.clientY + 8)));
  dockContextMenu.value = { dock, x, y };
}

const visibleProfiles = computed(() =>
  getVisibleProfilesForPlatform(props.state?.profiles || [], props.hostPlatform)
);

const activeProfile = computed(() => {
  return (
    props.state.profiles.find((p) => p.id === props.state.activeProfileId) ||
    props.state.profiles[0] ||
    null
  );
});

const activeButtons = computed(() => activeProfile.value?.buttons || []);
const activeDocks = computed(() => (Array.isArray(activeProfile.value?.docks) ? activeProfile.value.docks : []));

const groupedButtons = computed(() => groupProfileButtonsByDock(activeProfile.value));
const pinnedButtons = computed(() => groupedButtons.value.pinned);

function getDockButtons(dockId) {
  return groupedButtons.value.byDock.get(dockId) || [];
}

const visibleCanvasButtons = computed(() => {
  const out = [...pinnedButtons.value];
  for (const dock of activeDocks.value) {
    if (isDockOpen(dock.id)) {
      out.push(...getDockButtons(dock.id));
    }
  }
  return out;
});

function getButtonOwnerDock(btn) {
  if (!btn?.dockId) return null;
  return activeDocks.value.find((d) => d.id === btn.dockId) || null;
}

function maybeAutoCollapseButtonDock(btn) {
  const dock = getButtonOwnerDock(btn);
  if (dock) {
    scheduleDockAutoCollapse(dock, btn);
  }
}

const hasAnyOpenDock = computed(() => activeDocks.value.some((d) => isDockOpen(d.id)));

function resolveDockEdge(dock) {
  return resolveDockVisualEdge(dock?.xPct);
}

function dockHandleStyle(dock) {
  const edge = resolveDockEdge(dock);
  const y = `${dock?.yPct ?? 50}%`;
  if (edge === 'right' || edge === 'left') return { top: y };
  return { left: `${dock?.xPct ?? 50}%`, top: y };
}

function closeAllDocks({ onlyAutoCollapse = false } = {}) {
  for (const d of activeDocks.value) {
    if (!onlyAutoCollapse || d.autoCollapse) {
      setDockOpen(d.id, false);
    }
  }
}

function clearIdleDimTimer() {
  if (idleDimTimer) {
    clearTimeout(idleDimTimer);
    idleDimTimer = null;
  }
}

function scheduleIdleDim() {
  clearIdleDimTimer();
  if (
    props.state?.idleDim === false ||
    props.editing ||
    !props.visible ||
    hasAnyOpenDock.value ||
    props.state.collapsed ||
    toggledIds.size > 0 ||
    autoTapTimers.size > 0 ||
    Boolean(activeSwitcher.value)
  ) {
    isIdleDimmed.value = false;
    return;
  }
  idleDimTimer = setTimeout(() => {
    idleDimTimer = null;
    if (
      props.state?.idleDim !== false &&
      !props.editing &&
      !hasAnyOpenDock.value &&
      !props.state.collapsed &&
      toggledIds.size === 0 &&
      autoTapTimers.size === 0 &&
      !activeSwitcher.value
    ) {
      isIdleDimmed.value = true;
    }
  }, 4000);
}

function wakeFromIdleDim() {
  isIdleDimmed.value = false;
  scheduleIdleDim();
}

function clearDrawerAutoCollapseTimer() {
  if (drawerAutoCollapseTimer) {
    clearTimeout(drawerAutoCollapseTimer);
    drawerAutoCollapseTimer = null;
  }
}

function shouldAutoCollapseAfterTrigger(dock, btn) {
  if (!dock || !btn || props.editing || !dock.autoCollapse) return false;
  if (btn.type === 'action') {
    return btn.action !== 'toggle_drawer';
  }
  if (btn.type === 'text') return true;
  return btn.trigger === 'tap';
}

function scheduleDockAutoCollapse(dock, btn) {
  if (!shouldAutoCollapseAfterTrigger(dock, btn)) return;
  clearDrawerAutoCollapseTimer();
  drawerAutoCollapseTimer = setTimeout(() => {
    drawerAutoCollapseTimer = null;
    if (!props.editing && isDockOpen(dock.id) && dock.autoCollapse) {
      setDockOpen(dock.id, false);
    }
  }, 85);
}

const resolvedLayoutList = computed(() =>
  resolveNonOverlappingLayout(activeButtons.value, {
    viewportW: layoutViewport.value.width,
    viewportH: layoutViewport.value.height,
    orientation: activeOrientation.value,
  })
);

const resolvedGeomMap = computed(() => {
  const map = new Map();
  for (const item of resolvedLayoutList.value) {
    map.set(item.id, item);
  }
  return map;
});

function getButtonGeom(btn) {
  return resolvedGeomMap.value.get(btn.id) || resolveButtonGeometryForOrientation(btn, activeOrientation.value);
}

const singleSelectedButton = computed(() => {
  if (selectedIds.size !== 1) return null;
  const onlyId = selectedIds.values().next().value;
  return activeButtons.value.find((b) => b.id === onlyId) || null;
});

const singleSelectedGeometry = computed(() =>
  singleSelectedButton.value ? getButtonGeom(singleSelectedButton.value) : null
);

const allButtonsLocked = computed(() => {
  return activeButtons.value.length > 0 && activeButtons.value.every((b) => b.locked);
});

function deepClonePlain(val) {
  const raw = toRaw(val);
  try {
    return structuredClone(raw);
  } catch (_) {
    return JSON.parse(JSON.stringify(raw));
  }
}

/* ---------- Undo / Redo (Active-Profile Scoped structuredClone) ---------- */

function snapshotActiveProfile() {
  const prof = activeProfile.value;
  if (!prof) return snapshotFullEditState();
  return {
    scope: 'profile',
    profileId: prof.id,
    globalOpacity: props.state.globalOpacity,
    snapToGrid: Boolean(props.state.snapToGrid),
    showFloatingBall: props.state.showFloatingBall !== false,
    profile: deepClonePlain(prof),
  };
}

function snapshotFullEditState() {
  return {
    scope: 'all',
    activeProfileId: props.state.activeProfileId,
    globalOpacity: props.state.globalOpacity,
    snapToGrid: Boolean(props.state.snapToGrid),
    showFloatingBall: props.state.showFloatingBall !== false,
    profiles: props.state.profiles.map((p) => deepClonePlain(p)),
  };
}

function restoreEditState(snap) {
  if (!snap) return;
  props.state.globalOpacity = snap.globalOpacity;
  props.state.snapToGrid = Boolean(snap.snapToGrid);
  props.state.showFloatingBall = snap.showFloatingBall !== false;

  if (snap.scope === 'profile') {
    const idx = props.state.profiles.findIndex((p) => p.id === snap.profileId);
    if (idx >= 0) {
      props.state.profiles.splice(idx, 1, deepClonePlain(snap.profile));
      props.state.activeProfileId = snap.profileId;
    }
  } else {
    const cloned = snap.profiles.map((p) => deepClonePlain(p));
    props.state.profiles.splice(0, props.state.profiles.length, ...cloned);
    props.state.activeProfileId = cloned.some((p) => p.id === snap.activeProfileId)
      ? snap.activeProfileId
      : cloned[0]?.id || '';
  }
  pruneSelection();
}

function pushUndoEntry(snap) {
  undoStack.value.push(snap);
  if (undoStack.value.length > MAX_UNDO_HISTORY) {
    undoStack.value.shift();
  }
  redoStack.value = [];
}

function pushProfileUndoSnapshot(explicitSnap = null) {
  pushUndoEntry(explicitSnap || snapshotActiveProfile());
}

function pushFullUndoSnapshot() {
  pushUndoEntry(snapshotFullEditState());
}

function prepareControlUndo(e) {
  if (!props.editing) return;
  if (e?.target instanceof Element && e.target.closest('select')) return;
  if (!pendingControlUndoSnapshot) {
    pendingControlUndoSnapshot = snapshotActiveProfile();
  }
}

function commitControlUndoIfPending(e) {
  if (!props.editing || !pendingControlUndoSnapshot) return;
  if (e?.target instanceof Element && e.target.closest('select')) return;
  pushProfileUndoSnapshot(pendingControlUndoSnapshot);
  pendingControlUndoSnapshot = null;
}

function clearPendingControlUndo() {
  pendingControlUndoSnapshot = null;
}

function undo() {
  if (undoStack.value.length === 0) return;
  pendingControlUndoSnapshot = null;
  const prev = undoStack.value.pop();
  redoStack.value.push(prev.scope === 'all' ? snapshotFullEditState() : snapshotActiveProfile());
  restoreEditState(prev);
}

function redo() {
  if (redoStack.value.length === 0) return;
  pendingControlUndoSnapshot = null;
  const next = redoStack.value.pop();
  undoStack.value.push(next.scope === 'all' ? snapshotFullEditState() : snapshotActiveProfile());
  restoreEditState(next);
}

/* ---------- Drawer & Inspector Session Coordination ---------- */

function clearRightHold() {
  if (rightHoldState?.timer) {
    clearTimeout(rightHoldState.timer);
  }
  rightHoldState = null;
  rightHoldingBtnId.value = null;
}

function beginInspectorSession() {
  inspectorSession = {
    baseline: snapshotActiveProfile(),
    undoLen: undoStack.value.length,
  };
}

function clearInspectorSession() {
  inspectorSession = null;
}

function openEditorTab(tab) {
  openedViaQuickRightHold.value = false;
  if (tab === 'inspector' && singleSelectedButton.value && !(editorDrawerOpen.value && editorDrawerTab.value === 'inspector')) {
    beginInspectorSession();
  }
  if (editorDrawerOpen.value && editorDrawerTab.value === tab) {
    editorDrawerOpen.value = false;
    return;
  }
  editorDrawerTab.value = tab;
  editorDrawerOpen.value = true;
}

function closeEditorDrawer() {
  clearInspectorSession();
  editorDrawerOpen.value = false;
}

function openButtonEditorDirectly(btn) {
  if (!btn) return;
  vibrateTap();
  if (props.editing) {
    openedViaQuickRightHold.value = false;
    selectedIds.clear();
    selectedIds.add(btn.id);
    beginInspectorSession();
    editorDrawerTab.value = 'inspector';
    editorDrawerOpen.value = true;
  } else {
    pendingInspectBtnId = btn.id;
    emit('update:editing', true);
  }
}

function updateSelectedGeometry(patch) {
  const btn = singleSelectedButton.value;
  if (!btn || !patch) return;
  applyOrientationLayoutToButton(btn, activeOrientation.value, patch);
}

function setSelectedSyncOrientationSize(enabled) {
  const btn = singleSelectedButton.value;
  if (!btn) return;
  const nextEnabled = Boolean(enabled);
  if (Boolean(btn.syncOrientationSize) === nextEnabled) return;
  pushProfileUndoSnapshot();
  const geom = getButtonGeom(btn);
  setButtonSyncOrientationSize(btn, activeOrientation.value, nextEnabled, geom);
}

watch(
  () => props.state.activeProfileId,
  () => {
    clearSelection();
  }
);

function initEditModeSession() {
  releaseAllVirtualInputs();
  props.state.collapsed = false;
  multiSelectMode.value = false;
  undoStack.value = [];
  redoStack.value = [];
  pendingControlUndoSnapshot = null;
  editSessionBaseline = snapshotFullEditState();
  clearInspectorSession();
  openedViaQuickRightHold.value = false;

  if (pendingInspectBtnId) {
    const targetId = pendingInspectBtnId;
    pendingInspectBtnId = null;
    if (activeButtons.value.some((b) => b.id === targetId)) {
      selectedIds.clear();
      selectedIds.add(targetId);
      beginInspectorSession();
      openedViaQuickRightHold.value = true;
      editorDrawerTab.value = 'inspector';
      editorDrawerOpen.value = true;
    } else {
      editorDrawerOpen.value = false;
    }
  } else {
    editorDrawerOpen.value = false;
  }

  if (pendingOpenAction) {
    const act = pendingOpenAction;
    pendingOpenAction = null;
    if (act.kind === 'profiles') {
      editorDrawerTab.value = 'profiles';
      editorDrawerOpen.value = true;
    } else if (act.kind === 'transfer') {
      openTransferModal(act.mode || 'export');
    }
  }
}

watch(
  () => props.isStreaming,
  (streaming) => {
    if (!streaming) releaseAllVirtualInputs();
  }
);

watch(
  () => props.state.collapsed,
  (collapsed) => {
    if (collapsed) releaseAllVirtualInputs();
  }
);

function pruneSelection() {
  const valid = new Set(activeButtons.value.map((b) => b.id));
  for (const id of Array.from(selectedIds)) {
    if (!valid.has(id)) selectedIds.delete(id);
  }
  if (selectedIds.size !== 1) {
    clearInspectorSession();
  }
}

function clearSelection() {
  selectedIds.clear();
  clearInspectorSession();
}

function isButtonActiveVisual(btn) {
  if (toggledIds.has(btn.id)) return true;
  if (autoTapTimers.has(btn.id)) return true;
  if (activeSwitcher.value?.id === btn.id) return true;
  if (btn.type === 'action' && btn.action === 'soft_keyboard' && props.softKeyboardOpen) return true;
  return false;
}

function computeButtonAnchor(btn) {
  return computeButtonAnchorGeometry(
    btn,
    effectiveViewport.value.width,
    effectiveViewport.value.height,
    getButtonGeom(btn)
  );
}

function buttonStyle(btn) {
  return computeButtonStyle(btn, {
    globalOpacity: props.state.globalOpacity,
    editing: props.editing,
    softKeyboardOpen: props.softKeyboardOpen,
    keyboardLiftY: props.keyboardLiftY,
    resolvedGeom: getButtonGeom(btn),
    viewportH: effectiveViewport.value.height,
    visualViewportHeight: measuredViewport.visualHeight,
  });
}

function onLayerMouseDown(e) {
  if (!props.editing) {
    e.preventDefault();
  }
  e.stopPropagation();
}

function vibrateTap() {
  if (typeof navigator !== 'undefined' && typeof navigator.vibrate === 'function') {
    try {
      navigator.vibrate(8);
    } catch (_) {}
  }
}

/* ---------- Hold-Modifier Switcher Micro-Bar ---------- */

const switcherBarRef = ref(null);
const activeSwitcher = ref(null);
let switcherOutsidePointer = null;
let switcherWheelAccum = 0;
let switcherWheelLastEventAt = 0;
let switcherWheelLastStepAt = 0;

const switcherAnchorButton = computed(() => {
  if (!activeSwitcher.value || !props.visible || props.state.collapsed) return null;
  return activeButtons.value.find((b) => b.id === activeSwitcher.value.id) || null;
});

const switcherPlacement = computed(() => {
  const vw = effectiveViewport.value.width || 1280;
  const vh = effectiveViewport.value.height || 720;
  const isCompact = Boolean(switcherAnchorButton.value);
  const isTouchLike = vw <= 768;
  const barW = isCompact ? (isTouchLike ? 132 : 114) : (isTouchLike ? 268 : 238);
  const barH = isTouchLike ? 46 : 40;
  const anchor = switcherAnchorButton.value ? getButtonGeom(switcherAnchorButton.value) : null;
  return computeSwitcherBarPlacement({
    anchor,
    viewportW: vw,
    viewportH: vh,
    barW,
    barH,
    gap: 8,
    pad: 10,
  });
});

const switcherBarStyle = computed(() => computePanelInlineStyle(switcherPlacement.value));

function clearSwitcherAutoCommit() {
  switcherOutsidePointer = null;
  switcherWheelAccum = 0;
}

const runtimeDispatcher = createCustomButtonsRuntime({
  getSession: () => props.session,
  getActiveButtons: () => activeButtons.value,
  isStreaming: () => props.isStreaming,
  isEditing: () => props.editing,
  vibrate: vibrateTap,
  toggledIds,
  autoTapTimers,
  onSwitcherChange: (next) => {
    activeSwitcher.value = next;
    if (!next) {
      clearSwitcherAutoCommit();
    }
  },
});

function onSwitcherStep(direction) {
  clearSwitcherAutoCommit();
  vibrateTap();
  runtimeDispatcher.stepSwitcher(direction);
}

function onSwitcherConfirm() {
  clearSwitcherAutoCommit();
  vibrateTap();
  runtimeDispatcher.commitSwitcher();
}

function onSwitcherCancel() {
  clearSwitcherAutoCommit();
  vibrateTap();
  runtimeDispatcher.cancelSwitcher();
}

function startQuickSwitcher(spec) {
  if (!props.isStreaming || props.editing) return false;
  clearSwitcherAutoCommit();
  vibrateTap();
  return runtimeDispatcher.startOrStepSwitcher({
    id: spec?.id || 'quick-switcher',
    label: spec?.label || 'Alt+Tab',
    modifiers: spec?.modifiers || [0xa4],
    vk: spec?.vk || 0x09,
  });
}

function clearRuntimeDrag(pointerId) {
  const rd = runtimeDrags.get(pointerId);
  if (!rd) return null;
  if (rd.holdTimer) clearTimeout(rd.holdTimer);
  runtimeDrags.delete(pointerId);
  runtimeDraggingIds.delete(rd.btn.id);
  return rd;
}

function releaseAllVirtualInputs() {
  clearRightHold();
  clearSwitcherAutoCommit();
  for (const [, rd] of runtimeDrags.entries()) {
    if (rd.holdTimer) clearTimeout(rd.holdTimer);
  }
  runtimeDrags.clear();
  runtimeDraggingIds.clear();
  pressedIds.clear();
  runtimeDispatcher.releaseAllInputs();
}

/* ---------- Button Pointer & Drag Handlers ---------- */

function onButtonPointerDown(btn, e) {
  wakeFromIdleDim();
  if (e.button === 2) {
    e.preventDefault();
    clearRightHold();
    rightHoldingBtnId.value = btn.id;
    try {
      e.currentTarget?.setPointerCapture?.(e.pointerId);
    } catch (_) {}
    rightHoldState = {
      btn,
      pointerId: e.pointerId,
      startX: e.clientX,
      startY: e.clientY,
      timer: setTimeout(() => {
        const current = rightHoldState;
        clearRightHold();
        if (current) openButtonEditorDirectly(current.btn);
      }, RIGHT_HOLD_EDIT_MS),
    };
    return;
  }

  if (props.editing) {
    e.preventDefault();
    openedViaQuickRightHold.value = false;

    const addMode = multiSelectMode.value || e.shiftKey;
    if (addMode) {
      if (selectedIds.has(btn.id)) selectedIds.delete(btn.id);
      else selectedIds.add(btn.id);
      if (selectedIds.size !== 1) clearInspectorSession();
    } else if (!selectedIds.has(btn.id)) {
      selectedIds.clear();
      selectedIds.add(btn.id);
    }

    const movable = activeButtons.value.filter((b) => selectedIds.has(b.id));
    if (movable.length === 0) return;

    try {
      e.currentTarget?.setPointerCapture?.(e.pointerId);
    } catch (_) {}

    const origins = new Map();
    for (const m of movable) {
      const g = getButtonGeom(m);
      origins.set(m.id, { xPct: g.xPct, yPct: g.yPct });
    }

    dragState.value = {
      leadId: btn.id,
      pointerId: e.pointerId,
      startClientX: e.clientX,
      startClientY: e.clientY,
      origins,
      activeIds: new Set(movable.map((m) => m.id)),
      moved: false,
      snapshotPushed: false,
    };
    return;
  }

  // Runtime mode: action buttons fire in @click so iOS Safari preserves user activation
  if (btn.type === 'action') {
    pressedIds.add(btn.id);
    if (!btn.locked) {
      const g = getButtonGeom(btn);
      runtimeDrags.set(e.pointerId, {
        btn,
        startX: e.clientX,
        startY: e.clientY,
        origX: g.xPct,
        origY: g.yPct,
        moved: false,
        holdTimer: null,
        holdLatched: false,
        isAction: true,
        el: e.currentTarget,
      });
    }
    return;
  }

  e.preventDefault();
  try {
    e.currentTarget?.setPointerCapture?.(e.pointerId);
  } catch (_) {}
  pressedIds.add(btn.id);

  if (btn.locked || btn.trigger === 'hold') {
    runtimeDispatcher.triggerButtonDown(btn, e.pointerId);
    return;
  }

  const g = getButtonGeom(btn);
  const rd = {
    btn,
    startX: e.clientX,
    startY: e.clientY,
    origX: g.xPct,
    origY: g.yPct,
    moved: false,
    holdTimer: null,
    holdLatched: false,
    isAction: false,
    el: e.currentTarget,
  };
  runtimeDrags.set(e.pointerId, rd);
}

function handleRuntimeDragMove(e) {
  const rd = runtimeDrags.get(e.pointerId);
  if (!rd || rd.holdLatched) return;
  const dx = e.clientX - rd.startX;
  const dy = e.clientY - rd.startY;
  if (!rd.moved) {
    if (Math.hypot(dx, dy) < 8) return;
    rd.moved = true;
    if (rd.holdTimer) {
      clearTimeout(rd.holdTimer);
      rd.holdTimer = null;
    }
    runtimeDraggingIds.add(rd.btn.id);
    if (rd.isAction) {
      try {
        rd.el?.setPointerCapture?.(e.pointerId);
      } catch (_) {}
    }
  }
  const next = computeDraggedButtonPosition(
    rd.origX,
    rd.origY,
    dx,
    dy,
    effectiveViewport.value.width,
    effectiveViewport.value.height
  );
  applyOrientationLayoutToButton(rd.btn, activeOrientation.value, { xPct: next.xPct, yPct: next.yPct });
  dropTargetDockId.value = findDockHandleAtPoint(e.clientX, e.clientY);
}

function finishRuntimeDrag(btn, pointerId, cancelled = false) {
  const rd = clearRuntimeDrag(pointerId);
  const droppedDockId = dropTargetDockId.value;
  dropTargetDockId.value = null;
  if (!rd) {
    if (btn.type !== 'action') runtimeDispatcher.triggerButtonUp(pointerId);
    return;
  }
  if (rd.moved) {
    if (!cancelled && droppedDockId && activeDocks.value.some((d) => d.id === droppedDockId)) {
      btn.dockId = droppedDockId;
      btn.placement = 'drawer';
      // Nudge slightly inward off the handle edge so the dropped button stays clear of the chevron
      const g = getButtonGeom(btn);
      const edge = resolveDockEdge(activeDocks.value.find((d) => d.id === droppedDockId));
      const nudgedX = edge === 'right' ? Math.min(g.xPct, 90) : edge === 'left' ? Math.max(g.xPct, 10) : g.xPct;
      if (nudgedX !== g.xPct) {
        applyOrientationLayoutToButton(btn, activeOrientation.value, { xPct: nudgedX });
      }
      setDockOpen(droppedDockId, true);
      vibrateTap();
    }
    if (rd.isAction) {
      suppressClickBtnId = btn.id;
      clearTimeout(suppressClickTimer);
      suppressClickTimer = setTimeout(() => {
        suppressClickBtnId = null;
      }, 350);
      if (btn.action === 'soft_keyboard' && props.softKeyboardOpen) {
        emit('update-kb-anchor', computeButtonAnchor(btn));
      }
    }
    return;
  }
  if (rd.holdLatched) {
    runtimeDispatcher.triggerButtonUp(pointerId);
    return;
  }
  if (cancelled || rd.isAction) return;

  if (btn.trigger === 'hold') {
    vibrateTap();
    runtimeDispatcher.fireSinglePulse(btn);
  } else {
    runtimeDispatcher.triggerButtonDown(btn, pointerId);
  }
  maybeAutoCollapseButtonDock(btn);
}

function onButtonPointerMove(btn, e) {
  if (rightHoldState && rightHoldState.pointerId === e.pointerId) {
    if (Math.hypot(e.clientX - rightHoldState.startX, e.clientY - rightHoldState.startY) >= 10) {
      clearRightHold();
    }
    return;
  }
  if (!props.editing) {
    handleRuntimeDragMove(e);
    return;
  }
  if (!dragState.value || dragState.value.pointerId !== e.pointerId) return;

  const dxPx = e.clientX - dragState.value.startClientX;
  const dyPx = e.clientY - dragState.value.startClientY;
  if (!dragState.value.moved && Math.hypot(dxPx, dyPx) < 3) return;

  if (!dragState.value.snapshotPushed) {
    pushProfileUndoSnapshot();
    dragState.value.snapshotPushed = true;
  }
  dragState.value.moved = true;

  const vw = effectiveViewport.value.width || 1;
  const vh = effectiveViewport.value.height || 1;
  const leadOrig = dragState.value.origins.get(dragState.value.leadId) || dragState.value.origins.values().next().value;
  const resolvedSiblings = activeButtons.value.map((b) => ({ id: b.id, ...getButtonGeom(b) }));
  const snapped = computeSnapDragDeltas({
    leadOrig,
    dXPct: (dxPx / vw) * 100,
    dYPct: (dyPx / vh) * 100,
    buttons: resolvedSiblings,
    activeIds: dragState.value.activeIds,
    snapToGrid: props.state.snapToGrid,
  });

  const nextPositions = applyDragDeltaToPositions(dragState.value.origins, snapped.dXPct, snapped.dYPct);
  for (const item of activeButtons.value) {
    const nextPos = nextPositions.get(item.id);
    if (!nextPos) continue;
    applyOrientationLayoutToButton(item, activeOrientation.value, { xPct: nextPos.xPct, yPct: nextPos.yPct });
  }

  guideX.value = snapped.guideX;
  guideY.value = snapped.guideY;
  dropTargetDockId.value = findDockHandleAtPoint(e.clientX, e.clientY);
}

function onButtonPointerUp(btn, e) {
  if (rightHoldState && rightHoldState.pointerId === e.pointerId) {
    clearRightHold();
    e.preventDefault();
    return;
  }
  if (e.button === 2) {
    e.preventDefault();
    return;
  }
  if (props.editing) {
    if (dragState.value && dragState.value.pointerId === e.pointerId) {
      const moved = dragState.value.moved;
      const activeIds = dragState.value.activeIds;
      const droppedDockId = dropTargetDockId.value;
      dragState.value = null;
      guideX.value = null;
      guideY.value = null;
      dropTargetDockId.value = null;
      if (moved && droppedDockId && activeDocks.value.some((d) => d.id === droppedDockId)) {
        for (const item of activeButtons.value) {
          if (activeIds.has(item.id)) {
            item.dockId = droppedDockId;
            item.placement = 'drawer';
          }
        }
        setDockOpen(droppedDockId, true);
      }
    }
    return;
  }
  pressedIds.delete(btn.id);
  if (btn.type !== 'action') e.preventDefault();
  finishRuntimeDrag(btn, e.pointerId, e.type === 'pointercancel');
}

function onButtonLostCapture(btn, e) {
  if (rightHoldState && rightHoldState.pointerId === e.pointerId) {
    clearRightHold();
    return;
  }
  if (props.editing) {
    if (dragState.value && dragState.value.pointerId === e.pointerId) {
      dragState.value = null;
      guideX.value = null;
      guideY.value = null;
    }
    return;
  }
  pressedIds.delete(btn.id);
  finishRuntimeDrag(btn, e.pointerId, true);
}

function onButtonClick(btn) {
  if (props.editing || btn.type !== 'action') return;
  if (suppressClickBtnId === btn.id) {
    suppressClickBtnId = null;
    return;
  }
  wakeFromIdleDim();
  vibrateTap();
  if (btn.action === 'collapse_buttons') {
    props.state.collapsed = !props.state.collapsed;
    if (props.state.collapsed) closeAllDocks();
    return;
  }
  if (btn.action === 'toggle_drawer') {
    props.state.collapsed = false;
    if (hasAnyOpenDock.value) {
      closeAllDocks();
    } else if (activeDocks.value.length > 0) {
      setDockOpen(activeDocks.value[0].id, true);
    }
    return;
  }
  if (btn.action === 'soft_keyboard') {
    emit('client-action', { action: 'soft_keyboard', anchor: computeButtonAnchor(btn) });
    maybeAutoCollapseButtonDock(btn);
    return;
  }
  emit('client-action', { action: btn.action });
  maybeAutoCollapseButtonDock(btn);
}

function onButtonDblClick(btn) {
  if (!props.editing) return;
  openedViaQuickRightHold.value = false;
  selectedIds.clear();
  selectedIds.add(btn.id);
  beginInspectorSession();
  editorDrawerTab.value = 'inspector';
  editorDrawerOpen.value = true;
}

function onBackdropPointerDown() {
  if (!props.editing) return;
  clearSelection();
}

/* ---------- Multi-Dock Handle Drag & Tap Interactions ---------- */

function clearDockLongPress() {
  if (dockLongPressTimer) {
    clearTimeout(dockLongPressTimer);
    dockLongPressTimer = null;
  }
}

function onDockHandlePointerDown(dock, e) {
  if (e.button === 2) return;
  dockContextMenu.value = null;
  wakeFromIdleDim();
  try {
    e.currentTarget?.setPointerCapture?.(e.pointerId);
  } catch (_) {}
  dockDrag = {
    dock,
    pointerId: e.pointerId,
    startX: e.clientX,
    startY: e.clientY,
    origX: dock.xPct ?? 98,
    origY: dock.yPct ?? 50,
    moved: false,
    longPressed: false,
  };
  clearDockLongPress();
  if (!props.editing) {
    dockLongPressTimer = setTimeout(() => {
      dockLongPressTimer = null;
      if (dockDrag && !dockDrag.moved) {
        dockDrag.longPressed = true;
        vibrateTap();
        openDockContextMenu(dock, { clientX: dockDrag.startX, clientY: dockDrag.startY });
      }
    }, 480);
  }
}

function onDockHandlePointerMove(dock, e) {
  if (!dockDrag || dockDrag.pointerId !== e.pointerId || dockDrag.dock !== dock) return;
  const dx = e.clientX - dockDrag.startX;
  const dy = e.clientY - dockDrag.startY;
  if (!dockDrag.moved && Math.hypot(dx, dy) >= 6) {
    dockDrag.moved = true;
    draggingDockId.value = dock.id;
    clearDockLongPress();
  }
  if (!dockDrag.moved) return;
  const next = computeDraggedDockPosition(
    dockDrag.origX,
    dockDrag.origY,
    dx,
    dy,
    effectiveViewport.value.width,
    effectiveViewport.value.height
  );
  dock.xPct = next.xPct;
  dock.yPct = next.yPct;
}

function onDockHandlePointerUp(dock, e) {
  if (!dockDrag || dockDrag.pointerId !== e.pointerId || dockDrag.dock !== dock) return;
  clearDockLongPress();
  const wasTap = !dockDrag.moved && !dockDrag.longPressed;
  dockDrag = null;
  draggingDockId.value = null;
  if (wasTap) {
    vibrateTap();
    toggleDockOpen(dock.id);
  }
  wakeFromIdleDim();
}

function onDockHandlePointerCancel(dock, e) {
  if (dockDrag && dockDrag.pointerId === e.pointerId) {
    clearDockLongPress();
    dockDrag = null;
    draggingDockId.value = null;
  }
}

/* ---------- Corner Drag Resize ---------- */

function onResizePointerDown(btn, e) {
  pushProfileUndoSnapshot();
  try {
    e.currentTarget?.setPointerCapture?.(e.pointerId);
  } catch (_) {}
  const g = getButtonGeom(btn);
  resizeState = {
    btn,
    pointerId: e.pointerId,
    startX: e.clientX,
    startY: e.clientY,
    origW: g.width,
    origH: g.height,
  };
}

function onResizePointerMove(e) {
  if (!resizeState || resizeState.pointerId !== e.pointerId) return;
  const next = computeResizedDimensions({
    origW: resizeState.origW,
    origH: resizeState.origH,
    dxPx: e.clientX - resizeState.startX,
    dyPx: e.clientY - resizeState.startY,
    shape: resizeState.btn.shape,
  });
  applyOrientationLayoutToButton(resizeState.btn, activeOrientation.value, {
    width: next.width,
    height: next.height,
  });
}

function onResizePointerUp(e) {
  if (resizeState && resizeState.pointerId === e.pointerId) {
    resizeState = null;
  }
}

/* ---------- Edit Session & Batch Operations ---------- */

function finishEditing() {
  const hadEdits = undoStack.value.length > 0;
  editSessionBaseline = null;
  clearInspectorSession();
  emit('update:editing', false);
  if (hadEdits) emit('toast', t('play.custom_edit_saved'));
}

function cancelEditing() {
  if (editSessionBaseline) {
    restoreEditState(editSessionBaseline);
    editSessionBaseline = null;
  }
  clearInspectorSession();
  undoStack.value = [];
  redoStack.value = [];
  emit('update:editing', false);
  emit('toast', t('play.custom_edit_cancelled'));
}

function cancelInspector() {
  if (openedViaQuickRightHold.value) {
    cancelEditing();
    return;
  }
  if (inspectorSession) {
    const { baseline, undoLen } = inspectorSession;
    clearInspectorSession();
    pendingControlUndoSnapshot = null;
    restoreEditState(baseline);
    if (undoStack.value.length > undoLen) undoStack.value.length = undoLen;
    redoStack.value = [];
  }
  editorDrawerOpen.value = false;
}

function confirmInspector() {
  if (openedViaQuickRightHold.value) {
    finishEditing();
    return;
  }
  closeEditorDrawer();
}

function toggleSnapToGrid() {
  pushProfileUndoSnapshot();
  props.state.snapToGrid = !props.state.snapToGrid;
}

function toggleEditOrientation() {
  const next = getOppositeOrientation(activeOrientation.value);
  editOrientationOverride.value = next === detectedOrientation.value ? null : next;
}

function autoArrangeActiveOrientation() {
  if (activeButtons.value.length === 0) return;
  pushProfileUndoSnapshot();
  const orient = activeOrientation.value;
  const arranged = autoArrangeButtonsForOrientation(activeButtons.value, {
    viewportW: layoutViewport.value.width,
    viewportH: layoutViewport.value.height,
    orientation: orient,
  });
  const byId = new Map(activeButtons.value.map((b) => [b.id, b]));
  for (const item of arranged) {
    const target = byId.get(item.id);
    if (!target) continue;
    applyOrientationLayoutToButton(target, orient, {
      xPct: item.xPct,
      yPct: item.yPct,
      width: item.width,
      height: item.height,
    });
  }
  emit('toast', t('play.custom_orient_arranged', { orient: orientationDisplayName(orient) }));
}

function copyFromOtherOrientation() {
  if (activeButtons.value.length === 0) return;
  pushProfileUndoSnapshot();
  const orient = activeOrientation.value;
  const other = getOppositeOrientation(orient);
  for (const btn of activeButtons.value) {
    const srcGeom = resolveButtonGeometryForOrientation(btn, other);
    applyOrientationLayoutToButton(btn, orient, {
      xPct: srcGeom.xPct,
      yPct: srcGeom.yPct,
      width: srcGeom.width,
      height: srcGeom.height,
    });
  }
  emit('toast', t('play.custom_orient_copy_done', { orient: orientationDisplayName(other) }));
}

function toggleShowFloatingBall(checked) {
  pushProfileUndoSnapshot();
  props.state.showFloatingBall = Boolean(checked);
}

function toggleMultiSelectMode() {
  openedViaQuickRightHold.value = false;
  multiSelectMode.value = !multiSelectMode.value;
  if (!multiSelectMode.value && selectedIds.size > 1) {
    const first = selectedIds.values().next().value;
    selectedIds.clear();
    if (first) selectedIds.add(first);
  }
}

function selectProfile(id) {
  if (props.state.activeProfileId === id) return;
  if (props.state.profiles.some((p) => p.id === id)) {
    openedViaQuickRightHold.value = false;
    pushFullUndoSnapshot();
    props.state.activeProfileId = id;
    clearSelection();
  }
}

function addButtonFromTemplate(tpl) {
  if (!activeProfile.value) return;
  pushProfileUndoSnapshot();
  const placement = computeNewButtonPlacement(activeProfile.value.buttons.length);
  const adjustedTpl = adjustTemplateForPlatform(tpl, props.hostPlatform);
  const btn = createNewButton(
    { ...adjustedTpl, xPct: placement.xPct, yPct: placement.yPct },
    { hostPlatform: props.hostPlatform }
  );
  activeProfile.value.buttons.push(btn);
  selectedIds.clear();
  selectedIds.add(btn.id);
}

function addBlankCustomButton() {
  if (!activeProfile.value) return;
  beginInspectorSession();
  addButtonFromTemplate({
    label: 'Key',
    type: 'key',
    vk: 0x1b,
    trigger: 'tap',
    width: 54,
    height: 42,
  });
  inspectorTab.value = 'action';
  editorDrawerTab.value = 'inspector';
  editorDrawerOpen.value = true;
}

function toggleLockAll() {
  if (activeButtons.value.length === 0) return;
  pushProfileUndoSnapshot();
  const next = !allButtonsLocked.value;
  for (const b of activeButtons.value) b.locked = next;
}

function toggleSelectedLock() {
  if (!singleSelectedButton.value) return;
  pushProfileUndoSnapshot();
  singleSelectedButton.value.locked = !singleSelectedButton.value.locked;
}

function assignSelectedToDock(dockId) {
  if (!activeProfile.value || selectedIds.size === 0) return;
  const targetDockId = dockId && activeDocks.value.some((d) => d.id === dockId) ? dockId : null;
  pushProfileUndoSnapshot();
  for (const b of activeButtons.value) {
    if (selectedIds.has(b.id)) {
      b.dockId = targetDockId;
      b.placement = targetDockId ? 'drawer' : 'pinned';
    }
  }
  if (targetDockId) {
    setDockOpen(targetDockId, true);
  }
}

function createNewDock(rawLabel = '') {
  if (!activeProfile.value) return null;
  if (!Array.isArray(activeProfile.value.docks)) activeProfile.value.docks = [];
  if (activeProfile.value.docks.length >= MAX_DOCKS_PER_PROFILE) return null;
  pushProfileUndoSnapshot();
  const count = activeProfile.value.docks.length;
  const xPct = count % 2 === 0 ? 98 : 2;
  const yPct = Math.min(80, 32 + Math.floor(count / 2) * 18);
  const label = String(rawLabel || '').trim().slice(0, 14) || `${t('play.custom_dock_default_name')} ${count + 1}`;
  const dock = sanitizeDock({ id: createDockId(), label, xPct, yPct, autoCollapse: true });
  activeProfile.value.docks.push(dock);
  setDockOpen(dock.id, true);
  return dock;
}

function renameDockById({ dockId, label }) {
  const dock = activeDocks.value.find((d) => d.id === dockId);
  if (!dock) return;
  pushProfileUndoSnapshot();
  dock.label = String(label || '').trim().slice(0, 14);
}

function deleteDockById(dockId) {
  if (!activeProfile.value || !Array.isArray(activeProfile.value.docks)) return;
  const idx = activeProfile.value.docks.findIndex((d) => d.id === dockId);
  if (idx < 0) return;
  pushProfileUndoSnapshot();
  activeProfile.value.docks.splice(idx, 1);
  // Safely return dock buttons to outside pinned layer so no button is ever lost
  for (const b of activeButtons.value) {
    if (b.dockId === dockId) {
      b.dockId = null;
      b.placement = 'pinned';
    }
  }
}

function toggleDockAutoCollapse(dockId) {
  const dock = activeDocks.value.find((d) => d.id === dockId);
  if (!dock) return;
  pushProfileUndoSnapshot();
  dock.autoCollapse = !dock.autoCollapse;
}

function toggleIdleDim(checked) {
  props.state.idleDim = Boolean(checked);
  wakeFromIdleDim();
}

function setBatchLock(locked) {
  if (selectedIds.size === 0) return;
  pushProfileUndoSnapshot();
  for (const b of activeButtons.value) {
    if (selectedIds.has(b.id)) b.locked = locked;
  }
}

function duplicateSelectedButtons() {
  if (!activeProfile.value || selectedIds.size === 0) return;
  pushProfileUndoSnapshot();
  const srcList = activeButtons.value.filter((b) => selectedIds.has(b.id));
  const newIds = [];
  for (const src of srcList) {
    const g = getButtonGeom(src);
    const pos = computeDuplicateOffsetPosition(g.xPct, g.yPct);
    const copy = sanitizeButton({
      ...deepClonePlain(src),
      id: createButtonId(),
      locked: false,
      xPct: pos.xPct,
      yPct: pos.yPct,
    });
    if (copy.layouts?.[activeOrientation.value]) {
      copy.layouts[activeOrientation.value] = {
        ...copy.layouts[activeOrientation.value],
        xPct: pos.xPct,
        yPct: pos.yPct,
      };
    }
    activeProfile.value.buttons.push(copy);
    newIds.push(copy.id);
  }
  selectedIds.clear();
  for (const id of newIds) selectedIds.add(id);
}

function deleteSelectedButtons() {
  if (!activeProfile.value || selectedIds.size === 0) return;
  pushProfileUndoSnapshot();
  for (let i = activeProfile.value.buttons.length - 1; i >= 0; i--) {
    if (selectedIds.has(activeProfile.value.buttons[i].id)) {
      activeProfile.value.buttons.splice(i, 1);
    }
  }
  pruneSelection();
}

function getSelectedMovable() {
  return activeButtons.value
    .filter((b) => selectedIds.has(b.id))
    .map((b) => ({ ...b, ...getButtonGeom(b) }));
}

function applyButtonPatches(patches) {
  const byId = new Map(activeButtons.value.map((b) => [b.id, b]));
  for (const patch of patches) {
    const target = byId.get(patch.id);
    if (!target) continue;
    applyOrientationLayoutToButton(target, activeOrientation.value, patch);
  }
}

function alignSelected(mode) {
  const patches = computeAlignedPositions(getSelectedMovable(), mode);
  if (!patches.length) return;
  pushProfileUndoSnapshot();
  applyButtonPatches(patches);
}

function distributeSelected(axis) {
  const patches = computeDistributedPositions(getSelectedMovable(), axis);
  if (!patches.length) return;
  pushProfileUndoSnapshot();
  applyButtonPatches(patches);
}

function matchSizeSelected() {
  const patches = computeMatchedSizes(getSelectedMovable());
  if (!patches.length) return;
  pushProfileUndoSnapshot();
  applyButtonPatches(patches);
}

function nudgeSelected(dx, dy) {
  const patches = computeNudgedPositions(getSelectedMovable(), dx, dy);
  if (!patches.length) return;
  pushProfileUndoSnapshot();
  applyButtonPatches(patches);
}

function moveButtonLayer(btn, dir) {
  if (!activeProfile.value) return;
  const arr = activeProfile.value.buttons;
  const idx = arr.findIndex((b) => b.id === btn.id);
  if (idx < 0) return;
  pushProfileUndoSnapshot();
  const [item] = arr.splice(idx, 1);
  if (dir === 'front') arr.push(item);
  else arr.unshift(item);
}

function cycleTriggerMode(btn) {
  pushProfileUndoSnapshot();
  btn.trigger = getNextTriggerMode(btn.type, btn.trigger);
}

/* ---------- Profile Management ---------- */

function commitProfileRename({ profileId, name }) {
  const target = props.state.profiles.find((p) => p.id === profileId);
  if (!target) return;
  const trimmed = String(name || '').trim().slice(0, 40);
  if (trimmed && trimmed !== target.name) {
    pushFullUndoSnapshot();
    target.name = trimmed;
  }
}

function createBlankProfile(rawName = '') {
  openedViaQuickRightHold.value = false;
  pushFullUndoSnapshot();
  const customName = String(rawName || '').trim().slice(0, 40);
  const p = {
    id: createProfileId(),
    name: customName || t('play.custom_default_profile_name', { n: props.state.profiles.length + 1 }),
    builtin: false,
    buttons: [],
  };
  props.state.profiles.push(p);
  props.state.activeProfileId = p.id;
  clearSelection();
  editorDrawerTab.value = 'palette';
  editorDrawerOpen.value = true;
  emit('toast', t('play.custom_profile_created', { name: p.name }));
}

function saveCurrentAsNewProfile(rawName = '') {
  if (!activeProfile.value) return;
  openedViaQuickRightHold.value = false;
  pushFullUndoSnapshot();
  const customName = String(rawName || '').trim().slice(0, 40);
  const copy = {
    id: createProfileId(),
    name: customName || `${activeProfile.value.name} (${t('play.custom_copy_suffix')})`.slice(0, 40),
    builtin: false,
    buttons: activeProfile.value.buttons.map((b) =>
      sanitizeButton({ ...deepClonePlain(b), id: createButtonId() })
    ),
  };
  props.state.profiles.push(copy);
  props.state.activeProfileId = copy.id;
  clearSelection();
  emit('toast', t('play.custom_profile_created', { name: copy.name }));
}

function duplicateProfileById(profileId) {
  const src = props.state.profiles.find((p) => p.id === profileId);
  if (!src) return;
  openedViaQuickRightHold.value = false;
  pushFullUndoSnapshot();
  const copy = {
    id: createProfileId(),
    name: `${src.name} (${t('play.custom_copy_suffix')})`.slice(0, 40),
    builtin: false,
    buttons: src.buttons.map((b) => sanitizeButton({ ...deepClonePlain(b), id: createButtonId() })),
  };
  props.state.profiles.push(copy);
  props.state.activeProfileId = copy.id;
  clearSelection();
  emit('toast', t('play.custom_profile_created', { name: copy.name }));
}

function deleteProfileById(profileId) {
  if (props.state.profiles.length <= 1) return;
  const idx = props.state.profiles.findIndex((p) => p.id === profileId);
  if (idx < 0) return;
  openedViaQuickRightHold.value = false;
  pushFullUndoSnapshot();
  props.state.profiles.splice(idx, 1);
  if (!props.state.profiles.some((p) => p.id === props.state.activeProfileId)) {
    props.state.activeProfileId = props.state.profiles[0].id;
  }
  clearSelection();
}

function resetPresets() {
  openedViaQuickRightHold.value = false;
  pushFullUndoSnapshot();
  const builtins = createBuiltinProfiles();
  const customOnly = props.state.profiles.filter((p) => !p.builtin);
  props.state.profiles.splice(0, props.state.profiles.length, ...builtins, ...customOnly);
  props.state.builtinPresetsVersion = BUILTIN_PRESETS_VERSION;
  const curProfile = props.state.profiles.find((p) => p.id === props.state.activeProfileId);
  if (!curProfile || isBuiltinProfileMismatchedForHost(curProfile, props.hostPlatform)) {
    const isTouch =
      typeof window !== 'undefined' && Boolean(window.matchMedia?.('(pointer: coarse)').matches);
    props.state.activeProfileId = getRecommendedProfileId(props.state.profiles, {
      isTouch,
      hostPlatform: props.hostPlatform,
    });
  }
  clearSelection();
  emit('toast', t('play.custom_presets_restored'));
}

function openTransferModal(mode = 'export', targetId = null) {
  openedViaQuickRightHold.value = false;
  transferModal.mode = mode;
  transferModal.targetId = targetId;
  transferModal.open = true;
}

function onApplyImport({ parsed, importName, importStrategy }) {
  pushFullUndoSnapshot();
  if (typeof parsed.globalOpacity === 'number' && Number.isFinite(parsed.globalOpacity)) {
    props.state.globalOpacity = Math.round(Math.max(0.25, Math.min(1.0, parsed.globalOpacity)) * 100) / 100;
  }
  if (parsed.profiles.length === 1) {
    const single = parsed.profiles[0];
    const finalName = String(importName || '').trim().slice(0, 40) || single.name;
    if (importStrategy === 'replace' && activeProfile.value) {
      activeProfile.value.name = finalName;
      activeProfile.value.builtin = false;
      activeProfile.value.buttons.splice(
        0,
        activeProfile.value.buttons.length,
        ...single.buttons.map((b) => sanitizeButton({ ...b, id: createButtonId() }))
      );
    } else {
      const added = sanitizeProfile({ ...single, name: finalName, id: createProfileId(), builtin: false });
      props.state.profiles.push(added);
      props.state.activeProfileId = added.id;
    }
    clearSelection();
    transferModal.open = false;
    emit('toast', t('play.custom_imported_single', { name: finalName }));
  } else {
    const addedList = parsed.profiles.map((p) =>
      sanitizeProfile({ ...p, id: createProfileId(), builtin: false })
    );
    props.state.profiles.push(...addedList);
    if (addedList[0]) props.state.activeProfileId = addedList[0].id;
    clearSelection();
    transferModal.open = false;
    emit('toast', t('play.custom_imported_multi', { count: addedList.length }));
  }
}

/* ---------- Unified Escape Stack & Keyboard Shortcuts ---------- */

function isEditableEl(el) {
  if (!el || !el.tagName) return false;
  const tag = el.tagName.toUpperCase();
  return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT' || Boolean(el.isContentEditable);
}

useEscapeKey(
  () => Boolean(!props.editing && activeSwitcher.value),
  (e) => {
    if (isEditableEl(e.target)) return false;
    onSwitcherCancel();
  }
);

useEscapeKey(
  () => Boolean(props.editing),
  (e) => {
    if (isEditableEl(e.target)) return false;
    if (transferModal.open) {
      transferModal.open = false;
    } else if (editorDrawerOpen.value) {
      if (editorDrawerTab.value === 'inspector') cancelInspector();
      else editorDrawerOpen.value = false;
    } else if (selectedIds.size > 0) {
      clearSelection();
    } else {
      cancelEditing();
    }
  }
);

function onEditKeyDown(e) {
  if (!props.editing) {
    if (activeSwitcher.value && !isEditableEl(e.target) && (e.code === 'Enter' || e.code === 'NumpadEnter')) {
      e.preventDefault();
      e.stopImmediatePropagation();
      onSwitcherConfirm();
    }
    return;
  }
  if (isEditableEl(e.target) || e.key === 'Escape') return;

  e.preventDefault();
  e.stopImmediatePropagation();

  const mod = e.metaKey || e.ctrlKey;
  if (mod && e.code === 'KeyZ') {
    if (e.shiftKey) redo();
    else undo();
    return;
  }
  if (mod && e.code === 'KeyY') {
    redo();
    return;
  }
  if (selectedIds.size > 0) {
    const step = e.shiftKey ? 2 : 0.5;
    if (e.code === 'ArrowLeft') nudgeSelected(-step, 0);
    else if (e.code === 'ArrowRight') nudgeSelected(step, 0);
    else if (e.code === 'ArrowUp') nudgeSelected(0, -step);
    else if (e.code === 'ArrowDown') nudgeSelected(0, step);
    else if (e.code === 'Delete' || e.code === 'Backspace') deleteSelectedButtons();
  }
}

function onEditKeyUp(e) {
  if (!props.editing || isEditableEl(e.target)) return;
  e.preventDefault();
  e.stopImmediatePropagation();
}

function handleWindowBlur() {
  releaseAllVirtualInputs();
}

function handleVisibilityChange() {
  if (document.hidden) releaseAllVirtualInputs();
}

function onWindowPointerMove(e) {
  if (rightHoldState && rightHoldState.pointerId === e.pointerId) {
    if (Math.hypot(e.clientX - rightHoldState.startX, e.clientY - rightHoldState.startY) >= 10) {
      clearRightHold();
    }
    return;
  }
  if (!props.editing && runtimeDrags.has(e.pointerId)) {
    handleRuntimeDragMove(e);
  }
}

function onWindowPointerDownCapture(e) {
  const target = e.target;
  if (
    dockContextMenu.value &&
    !(target instanceof Element && target.closest('.cb-dock-menu'))
  ) {
    dockContextMenu.value = null;
  }
  if (
    !props.editing &&
    hasAnyOpenDock.value &&
    !(
      target instanceof Element &&
      target.closest('[data-play-ui-surface="custom-buttons-drawer"], [data-play-ui-surface="custom-buttons-fab"], .cb-btn')
    )
  ) {
    closeAllDocks({ onlyAutoCollapse: true });
  }
  if (props.editing || !activeSwitcher.value) return;
  if (
    target instanceof Element &&
    (switcherBarRef.value?.contains(target) || target.closest('[data-play-ui-surface], .cb-btn'))
  ) {
    switcherOutsidePointer = null;
    return;
  }
  switcherOutsidePointer = { id: e.pointerId, x: e.clientX, y: e.clientY };
}

function onWindowWheelCapture(e) {
  if (props.editing || !props.isStreaming || !activeSwitcher.value) return;
  if (isEditableEl(e.target)) return;
  e.preventDefault();
  e.stopImmediatePropagation();

  const delta = Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX;
  if (!delta) return;

  const now = Date.now();
  if (
    now - switcherWheelLastEventAt > 240 ||
    (switcherWheelAccum !== 0 && Math.sign(delta) !== Math.sign(switcherWheelAccum))
  ) {
    switcherWheelAccum = 0;
  }
  switcherWheelLastEventAt = now;
  switcherWheelAccum += delta;

  if (Math.abs(switcherWheelAccum) >= 32 && now - switcherWheelLastStepAt >= 80) {
    const dir = switcherWheelAccum > 0 ? 1 : -1;
    switcherWheelAccum = 0;
    switcherWheelLastStepAt = now;
    onSwitcherStep(dir);
  }
}

function onWindowPointerUp(e) {
  if (
    !props.editing &&
    activeSwitcher.value &&
    switcherOutsidePointer &&
    switcherOutsidePointer.id === e.pointerId
  ) {
    const dx = e.clientX - switcherOutsidePointer.x;
    const dy = e.clientY - switcherOutsidePointer.y;
    switcherOutsidePointer = null;
    if (e.type === 'pointerup' && Math.hypot(dx, dy) < 12) {
      clearSwitcherAutoCommit();
      runtimeDispatcher.commitSwitcher();
    }
  }
  if (rightHoldState && rightHoldState.pointerId === e.pointerId) {
    clearRightHold();
    return;
  }
  if (!props.editing && runtimeDrags.has(e.pointerId)) {
    const rd = runtimeDrags.get(e.pointerId);
    if (rd) {
      pressedIds.delete(rd.btn.id);
      finishRuntimeDrag(rd.btn, e.pointerId, e.type === 'pointercancel');
    }
  }
}

const isOverlayActive = computed(() => Boolean(props.visible || props.editing || activeSwitcher.value));
let globalListenersAttached = false;

function attachGlobalListeners() {
  if (globalListenersAttached || typeof window === 'undefined') return;
  globalListenersAttached = true;
  updateMeasuredViewport();
  window.addEventListener('keydown', onEditKeyDown, { capture: true });
  window.addEventListener('keyup', onEditKeyUp, { capture: true });
  window.addEventListener('pointerdown', onWindowPointerDownCapture, { capture: true });
  window.addEventListener('wheel', onWindowWheelCapture, { capture: true, passive: false });
  window.addEventListener('pointermove', onWindowPointerMove);
  window.addEventListener('pointerup', onWindowPointerUp);
  window.addEventListener('pointercancel', onWindowPointerUp);
  window.addEventListener('resize', updateMeasuredViewport);
  window.addEventListener('orientationchange', updateMeasuredViewport);
  window.visualViewport?.addEventListener('resize', updateMeasuredViewport);
  window.addEventListener('blur', handleWindowBlur);
  document.addEventListener('visibilitychange', handleVisibilityChange);
}

function detachGlobalListeners() {
  if (!globalListenersAttached || typeof window === 'undefined') return;
  globalListenersAttached = false;
  window.removeEventListener('keydown', onEditKeyDown, { capture: true });
  window.removeEventListener('keyup', onEditKeyUp, { capture: true });
  window.removeEventListener('pointerdown', onWindowPointerDownCapture, { capture: true });
  window.removeEventListener('wheel', onWindowWheelCapture, { capture: true });
  window.removeEventListener('pointermove', onWindowPointerMove);
  window.removeEventListener('pointerup', onWindowPointerUp);
  window.removeEventListener('pointercancel', onWindowPointerUp);
  window.removeEventListener('resize', updateMeasuredViewport);
  window.removeEventListener('orientationchange', updateMeasuredViewport);
  window.visualViewport?.removeEventListener('resize', updateMeasuredViewport);
  window.removeEventListener('blur', handleWindowBlur);
  document.removeEventListener('visibilitychange', handleVisibilityChange);
}

watch(
  isOverlayActive,
  (active) => {
    if (active) attachGlobalListeners();
    else detachGlobalListeners();
  },
  { immediate: true }
);

watch(
  () => props.editing,
  (isEdit, wasEdit) => {
    if (isEdit) {
      initEditModeSession();
    } else if (wasEdit) {
      editOrientationOverride.value = null;
      pendingInspectBtnId = null;
      pendingOpenAction = null;
      editSessionBaseline = null;
      clearInspectorSession();
      pendingControlUndoSnapshot = null;
      openedViaQuickRightHold.value = false;
      clearRightHold();
      clearSelection();
      editorDrawerOpen.value = false;
      multiSelectMode.value = false;
      transferModal.open = false;
      dragState.value = null;
      resizeState = null;
      guideX.value = null;
      guideY.value = null;
    }
  },
  { immediate: true }
);

watch(
  [
    () => props.visible,
    () => props.editing,
    hasAnyOpenDock,
    () => props.state.collapsed,
    () => props.state.idleDim,
    () => toggledIds.size,
    () => autoTapTimers.size,
    activeSwitcher,
  ],
  () => {
    scheduleIdleDim();
  },
  { immediate: true }
);

useEscapeKey(
  () => !props.editing && props.visible && hasAnyOpenDock.value,
  () => {
    closeAllDocks();
  }
);

onBeforeUnmount(() => {
  clearDockLongPress();
  clearDrawerAutoCollapseTimer();
  clearIdleDimTimer();
  clearRightHold();
  clearSwitcherAutoCommit();
  clearTimeout(suppressClickTimer);
  detachGlobalListeners();
  releaseAllVirtualInputs();
});

function containsNode(node) {
  return Boolean(rootRef.value && node instanceof Node && rootRef.value.contains(node));
}

function openProfileManager() {
  if (props.editing) {
    editorDrawerTab.value = 'profiles';
    editorDrawerOpen.value = true;
    transferModal.open = false;
  } else {
    pendingOpenAction = { kind: 'profiles' };
    emit('update:editing', true);
  }
}

function openTransferDialog(mode = 'export') {
  if (props.editing) {
    openTransferModal(mode);
  } else {
    pendingOpenAction = { kind: 'transfer', mode };
    emit('update:editing', true);
  }
}

defineExpose({
  containsNode,
  releaseAllVirtualInputs,
  openProfileManager,
  openTransferDialog,
  startQuickSwitcher,
});
</script>

<style scoped>
.cb-layer {
  position: fixed;
  inset: 0;
  pointer-events: none;
  user-select: none;
  -webkit-user-select: none;
}

.cb-edit-backdrop {
  position: fixed;
  inset: 0;
  z-index: var(--play-z-perf);
  pointer-events: auto;
  touch-action: none;
  background: transparent;
  cursor: default;
}

/* Alignment Guides */
.cb-guide {
  position: fixed;
  pointer-events: none;
  z-index: var(--play-z-guide);
  background: rgba(56, 189, 248, 0.85);
  box-shadow: 0 0 8px rgba(56, 189, 248, 0.65);
}

.cb-guide-v {
  top: 0;
  bottom: 0;
  width: 1px;
}

.cb-guide-h {
  left: 0;
  right: 0;
  height: 1px;
}

/* Individual Virtual Buttons */
.cb-btn {
  position: fixed;
  transform: translate(-50%, -50%);
  pointer-events: auto;
  touch-action: none;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  padding: 0 6px;
  border-style: solid;
  border-color: rgba(255, 255, 255, 0.22);
  background: rgba(16, 19, 27, 0.86);
  color: #f8fafc;
  font-weight: 600;
  line-height: 1;
  box-shadow: 0 2px 8px rgba(0, 0, 0, 0.32);
  contain: layout style;
  cursor: pointer;
  transition: transform 90ms ease, opacity 160ms ease, background-color 90ms ease, border-color 90ms ease;
  z-index: var(--play-z-hud);
}

.cb-btn-label {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
  pointer-events: none;
}

.cb-shape-rounded { border-radius: 10px; }
.cb-shape-pill { border-radius: 999px; }
.cb-shape-circle { border-radius: 50%; }

.cb-tone-ghost {
  background: rgba(16, 19, 27, 0.34);
  border-color: rgba(255, 255, 255, 0.3);
  box-shadow: none;
}

.cb-tone-blue { background: rgba(30, 58, 138, 0.72); border-color: rgba(96, 165, 250, 0.45); }
.cb-tone-green { background: rgba(20, 83, 45, 0.72); border-color: rgba(74, 222, 128, 0.42); }
.cb-tone-amber { background: rgba(120, 53, 15, 0.74); border-color: rgba(251, 191, 36, 0.45); }
.cb-tone-red { background: rgba(127, 29, 29, 0.74); border-color: rgba(248, 113, 113, 0.45); }

.cb-btn-pressed {
  transform: translate(-50%, -50%) scale(0.93);
  background: rgba(59, 130, 246, 0.85);
  border-color: rgba(191, 219, 254, 0.9);
  color: #ffffff;
}

.cb-btn-toggled {
  background: rgba(37, 99, 235, 0.88);
  border-color: rgba(147, 197, 253, 0.95);
  box-shadow: 0 0 0 2px rgba(96, 165, 250, 0.45), 0 4px 16px rgba(37, 99, 235, 0.5);
  color: #ffffff;
}

.cb-btn-autotap {
  background: rgba(13, 148, 136, 0.9);
  border-color: rgba(94, 234, 212, 0.95);
  animation: cb-pulse 0.85s ease-in-out infinite;
}

@keyframes cb-pulse {
  0%, 100% { box-shadow: 0 0 0 1px rgba(45, 212, 191, 0.4); }
  50% { box-shadow: 0 0 0 4px rgba(45, 212, 191, 0.7); }
}

.cb-btn-right-holding {
  border-color: rgba(56, 189, 248, 0.95);
  animation: cb-right-hold 380ms cubic-bezier(0.22, 1, 0.36, 1) forwards;
}

@keyframes cb-right-hold {
  0% { box-shadow: 0 0 0 0 rgba(56, 189, 248, 0.75); }
  100% { box-shadow: 0 0 0 6px rgba(56, 189, 248, 0.45), 0 0 18px rgba(56, 189, 248, 0.55); }
}

.cb-btn-runtime-movable,
.cb-btn-editing {
  cursor: grab;
}

.cb-btn-editing {
  border-style: dashed;
}

.cb-btn-editing.cb-btn-locked {
  border-style: solid;
}

.cb-btn-dragging {
  cursor: grabbing;
  z-index: var(--play-z-popover);
  transition: none;
  box-shadow: 0 8px 24px rgba(14, 165, 233, 0.45);
}

.cb-btn-selected {
  z-index: var(--play-z-fab);
  border-style: solid;
  border-color: #38bdf8;
  box-shadow: 0 0 0 2px rgba(56, 189, 248, 0.55), 0 6px 18px rgba(0, 0, 0, 0.45);
}

.cb-dot-toggle {
  position: absolute;
  top: 4px;
  right: 4px;
  width: 5px;
  height: 5px;
  border-radius: 50%;
  background: rgba(255, 255, 255, 0.35);
  pointer-events: none;
}

.cb-dot-toggle.active {
  background: #93c5fd;
  box-shadow: 0 0 6px #93c5fd;
}

.cb-dot-toggle.autotap.active {
  background: #5eead4;
  box-shadow: 0 0 6px #5eead4;
}

.cb-badge-lock,
.cb-badge-move {
  position: absolute;
  top: -5px;
  right: -5px;
  width: 16px;
  height: 16px;
  border-radius: 50%;
  background: rgba(15, 23, 42, 0.92);
  display: inline-flex;
  align-items: center;
  justify-content: center;
  pointer-events: none;
}

.cb-badge-lock {
  border: 1px solid rgba(251, 191, 36, 0.75);
  color: #fbbf24;
}

.cb-badge-move {
  border: 1px solid rgba(56, 189, 248, 0.75);
  color: #38bdf8;
}

.cb-resize-handle {
  position: absolute;
  right: -6px;
  bottom: -6px;
  width: 14px;
  height: 14px;
  border-radius: 50%;
  background: #38bdf8;
  border: 2px solid #0f172a;
  cursor: nwse-resize;
  touch-action: none;
  box-shadow: 0 2px 6px rgba(0, 0, 0, 0.5);
}

/* Idle auto-dim (pure CSS opacity, zero compositor blur cost) */
.cb-layer-idle-dim .cb-btn:not(:hover):not(:active):not(.cb-btn-pressed):not(.cb-btn-toggled),
.cb-layer-idle-dim .cb-dock-handle:not(:hover):not(:active):not(.cb-dock-handle-open) {
  opacity: 0.42 !important;
  transition: opacity 320ms ease, background-color 120ms ease, border-color 120ms ease;
}

/* Minimal Icon-Only Multi-Dock Handles (zero text clutter; snaps flush to edges or floats as a 30px pill) */
.cb-dock-handle {
  position: fixed;
  transform: translateY(-50%);
  pointer-events: auto;
  touch-action: none;
  contain: layout style;
  z-index: var(--play-z-fab);
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 22px;
  height: 38px;
  padding: 0;
  border: 1px solid rgba(255, 255, 255, 0.2);
  background: rgba(16, 19, 27, 0.86);
  color: var(--play-text);
  box-shadow: 0 2px 8px rgba(0, 0, 0, 0.32);
  opacity: 0.82;
  cursor: grab;
  transition: opacity 140ms ease, background-color 110ms ease, border-color 110ms ease;
}

.cb-dock-edge-right {
  right: max(0px, env(safe-area-inset-right));
  border-right: none;
  border-radius: 10px 0 0 10px;
}

.cb-dock-edge-left {
  left: max(0px, env(safe-area-inset-left));
  border-left: none;
  border-radius: 0 10px 10px 0;
}

.cb-dock-edge-float {
  transform: translate(-50%, -50%);
  width: 30px;
  height: 30px;
  border-radius: 50%;
}

.cb-dock-handle:hover,
.cb-dock-handle:active {
  opacity: 1;
}

.cb-dock-handle-dragging {
  cursor: grabbing;
  opacity: 1;
  border-color: var(--play-accent-border);
}

.cb-dock-handle-open {
  background: var(--play-accent-bg);
  border-color: var(--play-accent-border);
  color: var(--play-accent-fg);
  opacity: 0.96;
}

.cb-dock-handle-editing {
  border-style: dashed;
}

.cb-dock-drop-target {
  outline: 2px solid #38bdf8;
  outline-offset: 2px;
  background: rgba(56, 189, 248, 0.32) !important;
  opacity: 1 !important;
}

.cb-btn-editing.cb-btn-in-dock {
  border-style: dashed;
}

.cb-dock-count {
  font-size: 10px;
  font-variant-numeric: tabular-nums;
  line-height: 1;
  opacity: 0.85;
}

.cb-dock-menu {
  position: fixed;
  z-index: var(--play-z-floating);
  pointer-events: auto;
  display: flex;
  flex-direction: column;
  gap: 2px;
  min-width: 144px;
  padding: 4px;
  border-radius: 10px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(16, 19, 27, 0.95);
  box-shadow: 0 6px 18px rgba(0, 0, 0, 0.42);
}

.cb-dock-menu-item {
  display: flex;
  align-items: center;
  gap: 6px;
  width: 100%;
  padding: 6px 9px;
  border: none;
  border-radius: 6px;
  background: transparent;
  color: var(--play-text);
  font-size: 11.5px;
  text-align: left;
  cursor: pointer;
  white-space: nowrap;
}

.cb-dock-menu-item:hover {
  background: rgba(255, 255, 255, 0.1);
}

/* Active Hold-Modifier Switcher Micro-Bar (Alt+Tab / ⌘Tab) */
.cb-switcher-bar {
  position: fixed;
  pointer-events: auto;
  touch-action: none;
  z-index: var(--play-z-floating);
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 5px 6px;
  border-radius: var(--play-radius-pill);
  border: 1px solid var(--play-accent-border);
  background: rgba(16, 19, 27, 0.94);
  color: var(--play-text);
  box-shadow: 0 4px 14px rgba(0, 0, 0, 0.38);
  cursor: default !important;
}

.cb-switcher-side-left::before,
.cb-switcher-side-right::before,
.cb-switcher-side-above::before,
.cb-switcher-side-below::before {
  content: '';
  position: absolute;
  pointer-events: auto;
  cursor: default;
}

.cb-switcher-side-left::before { top: -4px; bottom: -4px; right: -12px; width: 12px; }
.cb-switcher-side-right::before { top: -4px; bottom: -4px; left: -12px; width: 12px; }
.cb-switcher-side-above::before { left: -4px; right: -4px; bottom: -12px; height: 12px; }
.cb-switcher-side-below::before { left: -4px; right: -4px; top: -12px; height: 12px; }

.cb-switcher-badge {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 0 4px;
  font-size: 12px;
  font-weight: 700;
  color: var(--play-text);
  white-space: nowrap;
  cursor: default;
}

.cb-switcher-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--play-accent-fg);
  box-shadow: 0 0 8px var(--play-accent-fg);
}

.cb-sw-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 4px;
  min-width: 30px;
  height: 30px;
  padding: 0 8px;
  border-radius: var(--play-radius-pill);
  border: 1px solid var(--play-border-strong);
  background: rgba(255, 255, 255, 0.08);
  color: var(--play-text);
  font-size: 12px;
  font-weight: 600;
  cursor: pointer !important;
  white-space: nowrap;
  transition: background-color 120ms ease, border-color 120ms ease, transform 80ms ease;
}

.cb-sw-btn:hover { background: rgba(255, 255, 255, 0.16); }
.cb-sw-btn:active { transform: scale(0.95); }

.cb-sw-btn-confirm {
  background: var(--play-accent-bg);
  border-color: var(--play-accent-border);
  color: var(--play-accent-fg);
  padding: 0 11px;
}

.cb-sw-btn-confirm.cb-sw-btn-icon-only { padding: 0 8px; }
.cb-sw-btn-cancel { border-color: rgba(239, 68, 68, 0.35); color: #fca5a5; }

@media (max-width: 768px), (pointer: coarse) {
  .cb-resize-handle {
    width: 22px;
    height: 22px;
    right: -10px;
    bottom: -10px;
  }

  .cb-dock-handle {
    width: 26px;
    height: 44px;
  }

  .cb-dock-edge-float {
    width: 34px;
    height: 34px;
  }

  .cb-sw-btn {
    min-width: 36px;
    height: 36px;
    padding: 0 10px;
    font-size: 13px;
  }

  .cb-sw-btn-confirm { padding: 0 13px; }
}
</style>
