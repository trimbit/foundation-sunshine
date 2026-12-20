<template>
  <!-- Lazy-loaded CustomButtons Editor Shell: Docked Top Toolbar + Contextual Selection Bar + Single Side PlayDrawer -->
  <div class="cb-editor-shell" data-play-ui-surface="custom-buttons-editor">
    <!-- Movable Compact Floating Editor Pill (drag anywhere on screen) -->
    <div
      ref="toolbarRef"
      class="cb-top-toolbar"
      :class="{ 'cb-top-toolbar-dragging': toolbarDragging }"
      :style="toolbarStyle"
      @pointerdown.stop
      @click.stop
    >
      <div
        class="cb-top-bar play-ui-scroll"
        @pointerdown="onToolbarPointerDown"
      >
        <span class="cb-bar-grip" :title="$t('play.drag_hud_hint')">
          <GripVertical :size="13" />
        </span>

        <button
          type="button"
          class="cb-tbtn cb-tbtn-accent"
          :class="{ active: drawerOpen && drawerTab === 'palette' }"
          @click="openTab('palette')"
          :title="$t('play.custom_add_btn')"
        >
          <Plus :size="13" />
          <span class="cb-tbtn-text">{{ $t('play.custom_add_btn') }}</span>
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: drawerOpen && drawerTab === 'profiles' }"
          @click="openTab('profiles')"
          :title="$t('play.custom_manage_profiles')"
        >
          <FolderCog :size="13" />
          <span class="cb-tbtn-text">{{ $t('play.custom_docks_title') }}</span>
        </button>

        <span class="cb-bar-sep"></span>

        <button type="button" class="cb-tbtn" :disabled="!canUndo" @click="emit('undo')" :title="$t('play.custom_undo')">
          <Undo2 :size="13" />
        </button>
        <button type="button" class="cb-tbtn" :disabled="!canRedo" @click="emit('redo')" :title="$t('play.custom_redo')">
          <Redo2 :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: showMoreTools }"
          @click="showMoreTools = !showMoreTools"
          :title="$t('play.custom_btn_settings')"
        >
          <SlidersHorizontal :size="13" />
        </button>

        <span class="cb-bar-sep"></span>

        <button type="button" class="cb-tbtn cb-tbtn-cancel" @click="emit('cancel-editing')" :title="$t('play.custom_cancel_edit')">
          <X :size="13" />
        </button>
        <button type="button" class="cb-tbtn cb-tbtn-done" @click="emit('finish-editing')" :title="$t('play.custom_save_edit')">
          <Check :size="13" />
          <span class="cb-tbtn-text">{{ $t('play.custom_save_edit') }}</span>
        </button>
      </div>

      <!-- Optional Expanded Layout Tools Strip (hidden by default to keep editor minimal) -->
      <div v-if="showMoreTools" class="cb-context-bar play-ui-scroll">
        <select
          class="cb-select cb-profile-select"
          :value="state.activeProfileId"
          :aria-label="$t('play.custom_profile')"
          @change="emit('select-profile', $event.target.value)"
        >
          <option v-for="p in profiles" :key="p.id" :value="p.id">
            {{ p.name }} ({{ p.buttons.length }})
          </option>
        </select>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: multiSelectMode }"
          @click="emit('toggle-multi-select')"
          :title="$t('play.custom_multi_select')"
        >
          <CheckSquare :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: state.snapToGrid }"
          @click="emit('toggle-snap-grid')"
          :title="$t('play.custom_snap_grid')"
        >
          <Grid3x3 :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: isOrientationPreview }"
          @click="emit('toggle-edit-orientation')"
          :title="$t('play.custom_orient_switch_hint')"
        >
          <Smartphone v-if="activeOrientation === 'portrait'" :size="13" />
          <Monitor v-else :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :disabled="!hasButtons"
          @click="emit('auto-arrange-orientation')"
          :title="$t('play.custom_orient_auto_arrange_hint')"
        >
          <LayoutGrid :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :disabled="!hasButtons"
          @click="emit('copy-other-orientation')"
          :title="$t('play.custom_orient_copy_from', { orient: oppositeOrientationLabel })"
        >
          <Copy :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: allButtonsLocked }"
          @click="emit('toggle-lock-all')"
          :title="allButtonsLocked ? $t('play.custom_unlock_all') : $t('play.custom_lock_all')"
        >
          <Lock v-if="allButtonsLocked" :size="13" />
          <Unlock v-else :size="13" />
        </button>

        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: transferModal.open }"
          @click="emit('open-transfer', 'export')"
          :title="$t('play.custom_import_export')"
        >
          <ArrowDownUp :size="13" />
        </button>

        <div class="cb-opacity-ctl" :title="$t('play.custom_global_opacity')">
          <span class="cb-opacity-label">{{ Math.round(state.globalOpacity * 100) }}%</span>
          <input
            type="range"
            class="cb-range cb-range-sm"
            min="0.25"
            max="1"
            step="0.05"
            :value="state.globalOpacity"
            @pointerdown="emit('prepare-control-undo', $event)"
            @input="onGlobalOpacityInput"
            @change="emit('clear-control-undo')"
          />
        </div>
      </div>

      <!-- Contextual Selection Action Strip (Single or Multi-Select) -->
      <div v-if="singleSelectedButton" class="cb-context-bar play-ui-scroll">
        <span class="cb-context-badge">{{ singleSelectedButton.label }}</span>
        <button
          v-if="supportsTriggerMode(singleSelectedButton.type)"
          type="button"
          class="cb-tbtn"
          @click="emit('cycle-trigger-mode', singleSelectedButton)"
          :title="$t('play.custom_trigger_mode')"
        >
          <span>{{ triggerShortLabel(singleSelectedButton.trigger) }}</span>
        </button>
        <select
          class="cb-select cb-dock-assign-select"
          :value="singleSelectedButton.dockId || ''"
          :title="$t('play.custom_placement_label')"
          @change="onAssignDockChange($event)"
        >
          <option value="">{{ $t('play.custom_placement_pinned') }}</option>
          <option v-for="d in activeDocks" :key="d.id" :value="d.id">
            {{ d.label || $t('play.custom_drawer_preview') }}
          </option>
          <option v-if="activeDocks.length < 6" value="__new__">+ {{ $t('play.custom_dock_add') }}</option>
        </select>
        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: singleSelectedButton.locked }"
          @click="emit('toggle-selected-lock')"
          :title="singleSelectedButton.locked ? $t('play.custom_unlock_btn') : $t('play.custom_lock_btn')"
        >
          <Lock v-if="singleSelectedButton.locked" :size="12" />
          <Unlock v-else :size="12" />
        </button>
        <button
          type="button"
          class="cb-tbtn cb-tbtn-accent"
          @click="openTab('inspector')"
          :title="$t('play.custom_btn_settings')"
        >
          <SlidersHorizontal :size="12" />
          <span>{{ $t('play.custom_btn_settings') }}</span>
        </button>
        <button type="button" class="cb-tbtn" @click="emit('duplicate-selected')" :title="$t('play.custom_duplicate_btn')">
          <Copy :size="12" />
        </button>
        <button type="button" class="cb-tbtn cb-tbtn-danger" @click="emit('delete-selected')" :title="$t('play.custom_delete_btn')">
          <Trash2 :size="12" />
        </button>
      </div>

      <div v-else-if="selectedCount >= 2" class="cb-context-bar play-ui-scroll">
        <span class="cb-context-badge">{{ $t('play.custom_selected_count', { count: selectedCount }) }}</span>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'left')" :title="$t('play.custom_align_left')">
          <AlignStartVertical :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'centerX')" :title="$t('play.custom_align_cx')">
          <AlignCenterVertical :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'right')" :title="$t('play.custom_align_right')">
          <AlignEndVertical :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'top')" :title="$t('play.custom_align_top')">
          <AlignStartHorizontal :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'centerY')" :title="$t('play.custom_align_cy')">
          <AlignCenterHorizontal :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('align-selected', 'bottom')" :title="$t('play.custom_align_bottom')">
          <AlignEndHorizontal :size="12" />
        </button>
        <span class="cb-bar-sep"></span>
        <button type="button" class="cb-tbtn" @click="emit('distribute-selected', 'h')" :title="$t('play.custom_dist_h')">
          <AlignHorizontalSpaceAround :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('distribute-selected', 'v')" :title="$t('play.custom_dist_v')">
          <AlignVerticalSpaceAround :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('match-size-selected')" :title="$t('play.custom_match_size')">
          <Maximize2 :size="12" />
        </button>
        <span class="cb-bar-sep"></span>
        <select
          class="cb-select cb-dock-assign-select"
          value="__batch__"
          :title="$t('play.custom_placement_label')"
          @change="onBatchAssignDockChange($event)"
        >
          <option value="__batch__" disabled>{{ $t('play.custom_placement_label') }}...</option>
          <option value="">{{ $t('play.custom_placement_pinned') }}</option>
          <option v-for="d in activeDocks" :key="d.id" :value="d.id">
            {{ d.label || $t('play.custom_drawer_preview') }}
          </option>
        </select>
        <button type="button" class="cb-tbtn" @click="emit('set-batch-lock', true)" :title="$t('play.custom_lock_btn')">
          <Lock :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('set-batch-lock', false)" :title="$t('play.custom_unlock_btn')">
          <Unlock :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('duplicate-selected')" :title="$t('play.custom_duplicate_btn')">
          <Copy :size="12" />
        </button>
        <button type="button" class="cb-tbtn cb-tbtn-danger" @click="emit('delete-selected')" :title="$t('play.custom_delete_btn')">
          <Trash2 :size="12" />
        </button>
        <button type="button" class="cb-tbtn" @click="emit('clear-selection')" :title="$t('play.custom_close')">
          <X :size="12" />
        </button>
      </div>
    </div>

    <!-- Empty Profile Quick Hint -->
    <div v-if="!hasButtons && !drawerOpen" class="cb-empty-hint" @pointerdown.stop @click.stop>
      <span>{{ $t('play.custom_edit_hint') }}</span>
      <button type="button" class="cb-tbtn cb-tbtn-accent" @click="openTab('palette')">
        <Plus :size="13" />
        <span>{{ $t('play.custom_add_btn') }}</span>
      </button>
    </div>

    <!-- Compact Movable Auto-Avoiding Floating Editor Window (never covers selected button) -->
    <PlayDrawer
      :open="drawerOpen"
      :title="$t('play.custom_buttons')"
      :streaming="true"
      size="sm"
      :preferred-side="autoDrawerSide"
      @close="emit('close-drawer')"
    >
      <template #icon>
        <LayoutGrid :size="15" />
      </template>

      <template #subheader>
        <div class="cb-drawer-tabs" role="tablist">
          <button
            type="button"
            role="tab"
            class="cb-drawer-tab"
            :class="{ active: drawerTab === 'inspector' }"
            :aria-selected="drawerTab === 'inspector'"
            @click="emit('update:drawerTab', 'inspector')"
          >
            <SlidersHorizontal :size="12" />
            <span>{{ $t('play.custom_btn_settings') }}</span>
          </button>
          <button
            type="button"
            role="tab"
            class="cb-drawer-tab"
            :class="{ active: drawerTab === 'palette' }"
            :aria-selected="drawerTab === 'palette'"
            @click="emit('update:drawerTab', 'palette')"
          >
            <Plus :size="12" />
            <span>{{ $t('play.custom_palette_title') }}</span>
          </button>
          <button
            type="button"
            role="tab"
            class="cb-drawer-tab"
            :class="{ active: drawerTab === 'profiles' }"
            :aria-selected="drawerTab === 'profiles'"
            @click="emit('update:drawerTab', 'profiles')"
          >
            <FolderCog :size="12" />
            <span>{{ $t('play.custom_profiles_btn') }}</span>
          </button>
        </div>
      </template>

      <!-- TAB 1: Button Property Inspector -->
      <template v-if="drawerTab === 'inspector'">
        <CustomButtonsInspector
          v-if="singleSelectedButton"
          :button="singleSelectedButton"
          :docks="activeDocks"
          :geometry="singleSelectedGeometry"
          :host-platform="hostPlatform"
          :tab="inspectorTab"
          :global-opacity="state.globalOpacity"
          :can-undo="canUndo"
          :can-redo="canRedo"
          :opened-via-quick-right-hold="openedViaQuickRightHold"
          @update:tab="emit('update:inspectorTab', $event)"
          @update-geometry="emit('update-geometry', $event)"
          @set-sync-orientation-size="emit('set-sync-orientation-size', $event)"
          @assign-dock="emit('assign-selected-dock', $event)"
          @toggle-lock="emit('toggle-selected-lock')"
          @duplicate="emit('duplicate-selected')"
          @delete="emit('delete-selected')"
          @undo="emit('undo')"
          @redo="emit('redo')"
          @cancel="emit('cancel-inspector')"
          @confirm="emit('confirm-inspector')"
          @push-undo="emit('push-undo')"
          @prepare-control-undo="emit('prepare-control-undo', $event)"
          @commit-control-undo="emit('commit-control-undo', $event)"
          @clear-control-undo="emit('clear-control-undo')"
          @nudge="(dx, dy) => emit('nudge', dx, dy)"
          @move-layer="(btn, dir) => emit('move-layer', btn, dir)"
        />
        <div v-else class="cb-inspector-empty">
          <p class="cb-inspector-empty-text">
            {{ selectedCount >= 2 ? $t('play.custom_selected_count', { count: selectedCount }) : $t('play.custom_edit_hint') }}
          </p>
          <div class="cb-inspector-empty-actions">
            <button type="button" class="cb-tbtn cb-tbtn-accent" @click="emit('add-blank')">
              <Plus :size="12" />
              <span>{{ $t('play.custom_blank_btn') }}</span>
            </button>
            <button type="button" class="cb-tbtn" @click="emit('update:drawerTab', 'palette')">
              <LayoutGrid :size="12" />
              <span>{{ $t('play.custom_palette_title') }}</span>
            </button>
          </div>
        </div>
      </template>

      <!-- TAB 2: Widget Palette -->
      <CustomButtonsPaletteDrawer
        v-else-if="drawerTab === 'palette'"
        :host-platform="hostPlatform"
        @add-blank="emit('add-blank')"
        @add-template="emit('add-template', $event)"
      />

      <!-- TAB 3: Profile Manager & Multi-Dock Manager -->
      <CustomButtonsProfilePanel
        v-else
        :profiles="profiles"
        :active-profile-id="state.activeProfileId"
        :active-docks="activeDocks"
        :active-buttons="activeProfile?.buttons || []"
        :idle-dim="state.idleDim !== false"
        :show-floating-ball="state.showFloatingBall"
        @select-profile="emit('select-profile', $event)"
        @create-blank-profile="emit('create-blank-profile', $event)"
        @save-current-as-profile="emit('save-current-as-profile', $event)"
        @rename-profile="emit('rename-profile', $event)"
        @duplicate-profile="emit('duplicate-profile', $event)"
        @export-profile="(id) => emit('open-transfer', 'export', id)"
        @delete-profile="emit('delete-profile', $event)"
        @create-dock="emit('create-dock', $event)"
        @rename-dock="emit('rename-dock', $event)"
        @delete-dock="emit('delete-dock', $event)"
        @toggle-dock-autocollapse="emit('toggle-dock-autocollapse', $event)"
        @toggle-idle-dim="emit('toggle-idle-dim', $event)"
        @toggle-show-floating-ball="emit('toggle-show-floating-ball', $event)"
        @open-import="emit('open-transfer', 'import')"
        @open-export-all="emit('open-transfer', 'export', '__all__')"
        @reset-presets="emit('reset-presets')"
      />
    </PlayDrawer>

    <!-- JSON Import / Export Modal -->
    <CustomButtonsTransferModal
      :open="transferModal.open"
      :initial-mode="transferModal.mode"
      :initial-target-id="transferModal.targetId"
      :state="state"
      :active-profile="activeProfile"
      @close="emit('close-transfer')"
      @apply-import="emit('apply-import', $event)"
      @toast="emit('toast', $event)"
    />
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import {
  AlignCenterHorizontal,
  AlignCenterVertical,
  AlignEndHorizontal,
  AlignEndVertical,
  AlignHorizontalSpaceAround,
  AlignStartHorizontal,
  AlignStartVertical,
  AlignVerticalSpaceAround,
  ArrowDownUp,
  Check,
  CheckSquare,
  Copy,
  FolderCog,
  Grid3x3,
  GripVertical,
  LayoutGrid,
  Lock,
  Maximize2,
  Monitor,
  Plus,
  Redo2,
  SlidersHorizontal,
  Smartphone,
  Trash2,
  Undo2,
  Unlock,
  X,
} from 'lucide-vue-next';
import PlayDrawer from './PlayDrawer.vue';
import CustomButtonsInspector from './CustomButtonsInspector.vue';
import CustomButtonsPaletteDrawer from './CustomButtonsPaletteDrawer.vue';
import CustomButtonsProfilePanel from './CustomButtonsProfilePanel.vue';
import CustomButtonsTransferModal from './CustomButtonsTransferModal.vue';
import { supportsTriggerMode } from './custom_buttons_layout.js';

const props = defineProps({
  state: { type: Object, required: true },
  profiles: { type: Array, required: true },
  activeProfile: { type: Object, default: null },
  hostPlatform: { type: String, default: '' },
  drawerOpen: { type: Boolean, default: false },
  drawerTab: { type: String, default: 'palette' },
  inspectorTab: { type: String, default: 'action' },
  transferModal: { type: Object, required: true },
  multiSelectMode: { type: Boolean, default: false },
  allButtonsLocked: { type: Boolean, default: false },
  canUndo: { type: Boolean, default: false },
  canRedo: { type: Boolean, default: false },
  selectedCount: { type: Number, default: 0 },
  singleSelectedButton: { type: Object, default: null },
  singleSelectedGeometry: { type: Object, default: null },
  openedViaQuickRightHold: { type: Boolean, default: false },
  activeOrientation: { type: String, default: 'landscape' },
  isOrientationPreview: { type: Boolean, default: false },
  hasButtons: { type: Boolean, default: false },
});

const emit = defineEmits([
  'update:drawerTab',
  'update:inspectorTab',
  'open-drawer-tab',
  'close-drawer',
  'select-profile',
  'toggle-edit-orientation',
  'auto-arrange-orientation',
  'copy-other-orientation',
  'undo',
  'redo',
  'toggle-multi-select',
  'toggle-snap-grid',
  'toggle-lock-all',
  'open-transfer',
  'close-transfer',
  'apply-import',
  'update:globalOpacity',
  'prepare-control-undo',
  'commit-control-undo',
  'clear-control-undo',
  'cancel-editing',
  'finish-editing',
  'cycle-trigger-mode',
  'toggle-selected-lock',
  'assign-selected-dock',
  'create-dock',
  'rename-dock',
  'delete-dock',
  'toggle-dock-autocollapse',
  'toggle-idle-dim',
  'duplicate-selected',
  'delete-selected',
  'align-selected',
  'distribute-selected',
  'match-size-selected',
  'set-batch-lock',
  'clear-selection',
  'update-geometry',
  'set-sync-orientation-size',
  'cancel-inspector',
  'confirm-inspector',
  'push-undo',
  'nudge',
  'move-layer',
  'add-blank',
  'add-template',
  'create-blank-profile',
  'save-current-as-profile',
  'rename-profile',
  'duplicate-profile',
  'delete-profile',
  'toggle-show-floating-ball',
  'reset-presets',
  'toast',
]);

const { t } = useI18n();

const showMoreTools = ref(false);
const toolbarRef = ref(null);
const toolbarDragging = ref(false);
const toolbarPos = ref(null); // { x, y } in px once dragged
let toolbarDragSession = null;

const toolbarStyle = computed(() => {
  if (!toolbarPos.value) return null;
  return {
    left: `${toolbarPos.value.x}px`,
    top: `${toolbarPos.value.y}px`,
    transform: 'none',
  };
});

// Auto-place floating editor window on opposite side of selected button so it never occludes it
const autoDrawerSide = computed(() => {
  if (props.singleSelectedGeometry && Number.isFinite(props.singleSelectedGeometry.xPct)) {
    return props.singleSelectedGeometry.xPct >= 50 ? 'left' : 'right';
  }
  return 'left';
});

function detachToolbarDragListeners() {
  window.removeEventListener('pointermove', onToolbarPointerMove);
  window.removeEventListener('pointerup', onToolbarPointerUp);
  window.removeEventListener('pointercancel', onToolbarPointerUp);
}

function onToolbarPointerDown(e) {
  if (e.pointerType === 'mouse' && e.button !== 0) return;
  if (e.target instanceof Element && e.target.closest('button, input, select, textarea, a')) return;
  const el = toolbarRef.value;
  if (!el) return;
  const rect = el.getBoundingClientRect();
  e.preventDefault();
  toolbarDragSession = {
    pointerId: e.pointerId,
    startX: e.clientX,
    startY: e.clientY,
    origX: rect.left,
    origY: rect.top,
    width: rect.width,
    height: rect.height,
    moved: false,
  };
  window.addEventListener('pointermove', onToolbarPointerMove);
  window.addEventListener('pointerup', onToolbarPointerUp);
  window.addEventListener('pointercancel', onToolbarPointerUp);
}

function onToolbarPointerMove(e) {
  if (!toolbarDragSession || toolbarDragSession.pointerId !== e.pointerId) return;
  const dx = e.clientX - toolbarDragSession.startX;
  const dy = e.clientY - toolbarDragSession.startY;
  if (!toolbarDragSession.moved && Math.hypot(dx, dy) < 4) return;
  toolbarDragSession.moved = true;
  toolbarDragging.value = true;
  const maxX = Math.max(8, window.innerWidth - toolbarDragSession.width - 8);
  const maxY = Math.max(8, window.innerHeight - toolbarDragSession.height - 8);
  toolbarPos.value = {
    x: Math.round(Math.min(maxX, Math.max(8, toolbarDragSession.origX + dx))),
    y: Math.round(Math.min(maxY, Math.max(8, toolbarDragSession.origY + dy))),
  };
}

function onToolbarPointerUp(e) {
  if (!toolbarDragSession || toolbarDragSession.pointerId !== e.pointerId) return;
  toolbarDragSession = null;
  toolbarDragging.value = false;
  detachToolbarDragListeners();
}

onBeforeUnmount(() => {
  detachToolbarDragListeners();
});

const activeDocks = computed(() =>
  Array.isArray(props.activeProfile?.docks) ? props.activeProfile.docks : []
);

function onAssignDockChange(e) {
  const val = e.target.value;
  if (val === '__new__') {
    emit('create-dock', '');
    e.target.value = props.singleSelectedButton?.dockId || '';
    return;
  }
  emit('assign-selected-dock', val || null);
}

function onBatchAssignDockChange(e) {
  const val = e.target.value;
  if (val === '__batch__') return;
  emit('assign-selected-dock', val || null);
  e.target.value = '__batch__';
}

const orientationShortLabel = computed(() =>
  props.activeOrientation === 'portrait'
    ? t('play.custom_orient_portrait')
    : t('play.custom_orient_landscape')
);

const oppositeOrientationLabel = computed(() =>
  props.activeOrientation === 'portrait'
    ? t('play.custom_orient_landscape')
    : t('play.custom_orient_portrait')
);

function triggerShortLabel(trigger) {
  if (trigger === 'hold') return t('play.custom_trigger_hold');
  if (trigger === 'toggle') return t('play.custom_trigger_toggle');
  if (trigger === 'autotap') return t('play.custom_trigger_autotap');
  if (trigger === 'switcher') return t('play.custom_trigger_switcher');
  return t('play.custom_trigger_tap');
}

function openTab(tab) {
  emit('open-drawer-tab', tab);
}

function onGlobalOpacityInput(e) {
  emit('commit-control-undo', e);
  emit('update:globalOpacity', Number(e.target.value));
}
</script>

<style scoped>
.cb-editor-shell {
  pointer-events: none;
}

.cb-top-toolbar {
  position: fixed;
  top: max(54px, calc(env(safe-area-inset-top) + 46px));
  left: 50%;
  transform: translateX(-50%);
  z-index: var(--play-z-floating);
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 6px;
  max-width: calc(100vw - 16px);
  pointer-events: none;
}

.cb-top-bar,
.cb-context-bar {
  pointer-events: auto;
  display: inline-flex;
  align-items: center;
  gap: 5px;
  max-width: 100%;
  overflow-x: auto;
  padding: 5px 8px;
  border-radius: var(--play-radius-panel);
  background: rgba(16, 19, 27, 0.94);
  border: 1px solid var(--play-border-strong);
  box-shadow: var(--play-shadow-panel);
  color: var(--play-text);
  scrollbar-width: none;
}

.cb-top-bar {
  cursor: grab;
  touch-action: none;
}

.cb-top-toolbar-dragging .cb-top-bar {
  cursor: grabbing;
}

.cb-bar-grip {
  display: inline-flex;
  align-items: center;
  color: var(--play-text-muted);
  padding: 0 2px;
  flex-shrink: 0;
}

.cb-top-bar::-webkit-scrollbar,
.cb-context-bar::-webkit-scrollbar {
  display: none;
}

.cb-profile-select {
  max-width: 145px;
  flex-shrink: 0;
}

.cb-opacity-ctl {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 0 4px;
  flex-shrink: 0;
}

.cb-opacity-label {
  font-size: 10px;
  font-variant-numeric: tabular-nums;
  color: var(--play-text-secondary);
  min-width: 28px;
  text-align: right;
}

.cb-context-badge {
  font-size: 11px;
  font-weight: 700;
  color: var(--play-accent-text);
  padding: 0 4px;
  white-space: nowrap;
  max-width: 120px;
  overflow: hidden;
  text-overflow: ellipsis;
}

.cb-empty-hint {
  position: fixed;
  top: 50%;
  left: 50%;
  transform: translate(-50%, -50%);
  z-index: var(--play-z-floating);
  pointer-events: auto;
  display: inline-flex;
  align-items: center;
  gap: 10px;
  padding: 10px 14px;
  border-radius: var(--play-radius-panel);
  background: var(--play-surface-panel);
  border: 1px solid var(--play-border-accent);
  box-shadow: var(--play-shadow-panel);
  color: var(--play-text);
  font-size: 12px;
}

.cb-drawer-tabs {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 4px;
  padding: 6px 10px;
  background: rgba(255, 255, 255, 0.02);
}

.cb-drawer-tab {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 4px;
  min-width: 0;
  padding: 6px 4px;
  border-radius: var(--play-radius-control);
  border: 1px solid transparent;
  background: transparent;
  color: var(--play-text-muted);
  font-size: 11px;
  font-weight: 600;
  white-space: nowrap;
  cursor: pointer;
  transition: background-color 140ms ease, color 140ms ease, border-color 140ms ease;
}

.cb-drawer-tab span {
  overflow: hidden;
  text-overflow: ellipsis;
}

.cb-drawer-tab.active {
  background: var(--play-accent-soft);
  border-color: var(--play-accent-border);
  color: var(--play-text);
}

.cb-inspector-empty {
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 10px;
  padding: 20px 10px;
  text-align: center;
}

.cb-inspector-empty-text {
  margin: 0;
  font-size: 12px;
  color: var(--play-text-muted);
}

.cb-inspector-empty-actions {
  display: inline-flex;
  gap: 8px;
}

@media (max-width: 768px) {
  .cb-top-toolbar {
    top: max(60px, calc(env(safe-area-inset-top) + 52px));
  }
}
</style>
