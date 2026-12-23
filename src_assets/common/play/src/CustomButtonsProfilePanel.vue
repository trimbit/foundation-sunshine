<template>
  <!-- Docked Profile Manager Panel -->
  <div class="cb-pm-docked">
    <!-- Create Custom Profile -->
    <div class="cb-pm-create">
      <input
        type="text"
        class="cb-input cb-pm-create-input"
        v-model="newProfileName"
        :placeholder="$t('play.custom_new_profile_placeholder')"
        maxlength="40"
        @keydown.enter.prevent="onCreateBlankProfile"
      />
      <button type="button" class="cb-tbtn cb-tbtn-accent" @click="onCreateBlankProfile">
        <FilePlus2 :size="13" />
        <span>{{ $t('play.custom_new_blank_short') }}</span>
      </button>
      <button
        type="button"
        class="cb-tbtn"
        @click="onSaveCurrentAsNewProfile"
        :title="$t('play.custom_save_as_profile_hint')"
      >
        <Copy :size="13" />
        <span>{{ $t('play.custom_save_as_short') }}</span>
      </button>
    </div>

    <!-- Profiles List -->
    <div class="cb-pm-list">
      <div
        v-for="p in profiles"
        :key="p.id"
        class="cb-pm-item"
        :class="{ active: p.id === activeProfileId }"
        @click="renamingProfileId !== p.id && emit('select-profile', p.id)"
      >
        <template v-if="renamingProfileId === p.id">
          <input
            type="text"
            class="cb-input cb-pm-rename-input"
            v-model="renameBuffer"
            maxlength="40"
            @click.stop
            @keydown.enter.prevent="onCommitProfileRename(p.id)"
            @keydown.esc.prevent="cancelProfileRename"
          />
          <div class="cb-pm-item-actions" @click.stop>
            <button
              type="button"
              class="cb-tbtn cb-tbtn-done"
              @click="onCommitProfileRename(p.id)"
              :title="$t('play.custom_rename')"
            >
              <Check :size="12" />
            </button>
            <button type="button" class="cb-tbtn" @click="cancelProfileRename">
              <X :size="12" />
            </button>
          </div>
        </template>

        <template v-else>
          <div class="cb-pm-item-main">
            <div class="cb-pm-item-name">
              <Check v-if="p.id === activeProfileId" :size="12" class="cb-pm-active-icon" />
              <span class="cb-pm-name-text">{{ p.name }}</span>
            </div>
            <div class="cb-pm-item-meta">
              <span class="cb-pm-badge" :class="p.builtin ? 'cb-pm-badge-builtin' : 'cb-pm-badge-custom'">
                {{ p.builtin ? $t('play.custom_profile_builtin') : $t('play.custom_profile_custom') }}
              </span>
              <span
                v-if="p.device === 'desktop' || p.device === 'mobile'"
                class="cb-pm-badge"
                :class="p.device === 'desktop' ? 'cb-pm-badge-desktop' : 'cb-pm-badge-mobile'"
              >
                {{ p.device === 'desktop' ? $t('play.custom_profile_desktop') : $t('play.custom_profile_mobile') }}
              </span>
              <span>{{ $t('play.custom_profile_btn_count', { count: p.buttons.length }) }}</span>
            </div>
          </div>
          <div class="cb-pm-item-actions" @click.stop>
            <button type="button" class="cb-tbtn" @click="startProfileRename(p)" :title="$t('play.custom_rename')">
              <Pencil :size="12" />
            </button>
            <button
              type="button"
              class="cb-tbtn"
              @click="emit('duplicate-profile', p.id)"
              :title="$t('play.custom_duplicate_profile')"
            >
              <Copy :size="12" />
            </button>
            <button
              type="button"
              class="cb-tbtn"
              @click="emit('export-profile', p.id)"
              :title="$t('play.custom_export_json')"
            >
              <Download :size="12" />
            </button>
            <button
              v-if="profiles.length > 1"
              type="button"
              class="cb-tbtn cb-tbtn-danger"
              @click="onDeleteProfile(p.id)"
              :title="$t('play.custom_delete_profile')"
            >
              <Trash2 :size="12" />
            </button>
          </div>
        </template>
      </div>
    </div>

    <!-- Multi-Dock Manager & Idle Auto-Dim -->
    <div class="cb-pm-dock-card">
      <div class="cb-pm-dock-head">
        <span class="cb-pm-dock-title">{{ $t('play.custom_docks_title') }} ({{ activeDocks.length }}/6)</span>
        <button
          type="button"
          class="cb-tbtn cb-tbtn-accent"
          :disabled="activeDocks.length >= 6"
          @click="emit('create-dock', '')"
        >
          <Plus :size="12" />
          <span>{{ $t('play.custom_dock_add') }}</span>
        </button>
      </div>

      <div v-if="activeDocks.length === 0" class="cb-pm-dock-empty">
        {{ $t('play.custom_docks_empty') }}
      </div>

      <div v-for="dock in activeDocks" :key="dock.id" class="cb-pm-dock-item">
        <input
          type="text"
          class="cb-input cb-pm-dock-name"
          :value="dock.label"
          :placeholder="$t('play.custom_drawer_preview')"
          maxlength="14"
          @change="onDockLabelChange(dock.id, $event)"
        />
        <span class="cb-pm-dock-count">{{ dockButtonCount(dock.id) }}</span>
        <button
          type="button"
          class="cb-tbtn"
          :class="{ active: !dock.autoCollapse }"
          :title="dock.autoCollapse ? $t('play.custom_drawer_pin_hint') : $t('play.custom_drawer_unpin_hint')"
          @click="emit('toggle-dock-autocollapse', dock.id)"
        >
          <Pin v-if="!dock.autoCollapse" :size="12" />
          <PinOff v-else :size="12" />
        </button>
        <button
          type="button"
          class="cb-tbtn cb-tbtn-danger"
          :title="$t('play.custom_dock_delete')"
          @click="emit('delete-dock', dock.id)"
        >
          <Trash2 :size="12" />
        </button>
      </div>

      <label class="cb-pm-toggle">
        <input
          type="checkbox"
          :checked="idleDim"
          @change="onIdleDimChange"
        />
        <span>{{ $t('play.custom_idle_dim') }}</span>
      </label>

      <label class="cb-pm-toggle">
        <input
          type="checkbox"
          :checked="showFloatingBall"
          @change="onShowFloatingBallChange"
        />
        <span>{{ $t('play.custom_show_fab') }}</span>
      </label>
    </div>

    <!-- Manager Footer -->
    <div class="cb-pm-footer">
      <div class="cb-pm-footer-btns">
        <button type="button" class="cb-tbtn" @click="emit('open-import')">
          <Upload :size="12" />
          <span>{{ $t('play.custom_import_json') }}</span>
        </button>
        <button type="button" class="cb-tbtn" @click="emit('open-export-all')">
          <Download :size="12" />
          <span>{{ $t('play.custom_export_all') }}</span>
        </button>
        <button type="button" class="cb-tbtn" @click="emit('reset-presets')">
          <RotateCcw :size="12" />
          <span>{{ $t('play.custom_reset_presets') }}</span>
        </button>
      </div>
    </div>
  </div>
</template>

<script setup>
import { ref } from 'vue';
import {
  Check,
  Copy,
  Download,
  FilePlus2,
  Pencil,
  Pin,
  PinOff,
  Plus,
  RotateCcw,
  Trash2,
  Upload,
  X,
} from 'lucide-vue-next';

const props = defineProps({
  profiles: { type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array), required: true },
  activeProfileId: { type: String, default: '' },
  activeDocks: { type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array), default: () => [] },
  activeButtons: { type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array), default: () => [] },
  idleDim: { type: Boolean, default: true },
  showFloatingBall: { type: Boolean, default: true },
});

const emit = defineEmits([
  'select-profile',
  'create-blank-profile',
  'save-current-as-profile',
  'rename-profile',
  'duplicate-profile',
  'export-profile',
  'delete-profile',
  'create-dock',
  'rename-dock',
  'delete-dock',
  'toggle-dock-autocollapse',
  'toggle-idle-dim',
  'toggle-show-floating-ball',
  'open-import',
  'open-export-all',
  'reset-presets',
]);

function dockButtonCount(dockId) {
  return (props.activeButtons || []).filter((b) => b.dockId === dockId).length;
}

function onDockLabelChange(dockId, event) {
  const input = /** @type {HTMLInputElement | null} */ (event?.target);
  if (input) emit('rename-dock', { dockId, label: input.value });
}

function onIdleDimChange(event) {
  const input = /** @type {HTMLInputElement | null} */ (event?.target);
  if (input) emit('toggle-idle-dim', input.checked);
}

function onShowFloatingBallChange(event) {
  const input = /** @type {HTMLInputElement | null} */ (event?.target);
  if (input) emit('toggle-show-floating-ball', input.checked);
}

const newProfileName = ref('');
const renamingProfileId = ref(null);
const renameBuffer = ref('');

function startProfileRename(profile) {
  renamingProfileId.value = profile.id;
  renameBuffer.value = profile.name || '';
}

function cancelProfileRename() {
  renamingProfileId.value = null;
  renameBuffer.value = '';
}

function onCommitProfileRename(profileId) {
  emit('rename-profile', { profileId, name: renameBuffer.value });
  cancelProfileRename();
}

function onCreateBlankProfile() {
  const name = newProfileName.value;
  newProfileName.value = '';
  emit('create-blank-profile', name);
}

function onSaveCurrentAsNewProfile() {
  const name = newProfileName.value;
  newProfileName.value = '';
  emit('save-current-as-profile', name);
}

function onDeleteProfile(profileId) {
  if (renamingProfileId.value === profileId) {
    cancelProfileRename();
  }
  emit('delete-profile', profileId);
}
</script>

<style scoped>
.cb-pm-docked {
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.cb-pm-create {
  display: flex;
  align-items: center;
  gap: 5px;
  flex-wrap: wrap;
}

.cb-pm-create-input {
  flex: 1;
  min-width: 120px;
}

.cb-pm-list {
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.cb-pm-item {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding: 7px 9px;
  border-radius: 10px;
  border: 1px solid rgba(255, 255, 255, 0.12);
  background: rgba(255, 255, 255, 0.05);
  cursor: pointer;
  transition: background-color 120ms ease, border-color 120ms ease;
}

.cb-pm-item:hover {
  background: rgba(255, 255, 255, 0.1);
}

.cb-pm-item.active {
  background: var(--play-accent-soft);
  border-color: var(--play-accent-border);
}

.cb-pm-item-main {
  display: flex;
  flex-direction: column;
  gap: 2px;
  min-width: 0;
  flex: 1;
}

.cb-pm-item-name {
  display: flex;
  align-items: center;
  gap: 5px;
  font-size: 12px;
  font-weight: 600;
  color: #f8fafc;
}

.cb-pm-active-icon {
  color: #38bdf8;
  flex-shrink: 0;
}

.cb-pm-name-text {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.cb-pm-item-meta {
  display: flex;
  align-items: center;
  gap: 6px;
  font-size: 10px;
  color: #94a3b8;
}

.cb-pm-badge {
  padding: 1px 5px;
  border-radius: 4px;
  font-size: 9px;
  font-weight: 600;
}

.cb-pm-badge-custom {
  background: rgba(59, 130, 246, 0.25);
  color: #93c5fd;
}

.cb-pm-badge-builtin {
  background: rgba(148, 163, 184, 0.2);
  color: #cbd5e1;
}

.cb-pm-badge-desktop {
  background: rgba(124, 92, 255, 0.24);
  color: #c4b5fd;
}

.cb-pm-badge-mobile {
  background: rgba(20, 184, 166, 0.24);
  color: #5eead4;
}

.cb-pm-rename-input {
  flex: 1;
  min-width: 0;
}

.cb-pm-item-actions {
  display: inline-flex;
  align-items: center;
  gap: 3px;
  flex-shrink: 0;
}

.cb-pm-dock-card {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding: 9px 10px;
  border-radius: 10px;
  border: 1px solid rgba(255, 255, 255, 0.1);
  background: rgba(255, 255, 255, 0.03);
}

.cb-pm-dock-title {
  font-size: 11px;
  font-weight: 700;
  color: rgba(226, 232, 240, 0.9);
  letter-spacing: 0.02em;
}

.cb-pm-dock-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.cb-pm-dock-empty {
  font-size: 11px;
  color: rgba(148, 163, 184, 0.8);
}

.cb-pm-dock-item {
  display: flex;
  align-items: center;
  gap: 5px;
}

.cb-pm-dock-name {
  flex: 1;
  min-width: 0;
}

.cb-pm-dock-count {
  font-size: 10px;
  color: rgba(148, 163, 184, 0.9);
  min-width: 18px;
  text-align: center;
  font-variant-numeric: tabular-nums;
}

.cb-pm-footer {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding-top: 8px;
  border-top: 1px solid rgba(255, 255, 255, 0.1);
}

.cb-pm-toggle {
  display: flex;
  align-items: center;
  gap: 8px;
  padding: 2px;
  font-size: 12px;
  color: #e2e8f0;
  cursor: pointer;
}

.cb-pm-footer-btns {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}
</style>
