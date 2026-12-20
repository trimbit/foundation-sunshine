<template>
  <!-- JSON Import / Export Modal (Single Profile & All Profiles Bundle) -->
  <div v-if="open" class="cb-modal-backdrop" @pointerdown.stop @click.stop="emit('close')">
    <div class="cb-modal" data-play-ui-surface="custom-buttons-modal" @click.stop>
      <div class="cb-ins-header">
        <span class="cb-ins-title">
          <span>{{ $t('play.custom_import_export') }}</span>
        </span>
        <button type="button" class="cb-tbtn" @click="emit('close')">
          <X :size="14" />
        </button>
      </div>
      <div class="cb-modal-body">
        <div class="cb-modal-toolbar">
          <div class="cb-seg">
            <button
              type="button"
              class="cb-seg-btn"
              :class="{ active: mode === 'export' }"
              @click="switchTransferMode('export')"
            >
              <Download :size="12" />
              <span>{{ $t('play.custom_export_json') }}</span>
            </button>
            <button
              type="button"
              class="cb-seg-btn"
              :class="{ active: mode === 'import' }"
              @click="switchTransferMode('import')"
            >
              <Upload :size="12" />
              <span>{{ $t('play.custom_import_json') }}</span>
            </button>
          </div>

          <div v-if="mode === 'export'" class="cb-seg">
            <button
              type="button"
              class="cb-seg-btn"
              :class="{ active: exportScope === 'current' }"
              @click="setExportScope('current')"
            >
              {{ $t('play.custom_export_current') }}
            </button>
            <button
              type="button"
              class="cb-seg-btn"
              :class="{ active: exportScope === 'all' }"
              @click="setExportScope('all')"
            >
              {{ $t('play.custom_export_all') }}
            </button>
          </div>
        </div>

        <div v-if="mode === 'export'" class="cb-modal-summary">
          {{ exportSummaryText }}
        </div>

        <div
          class="cb-dropzone"
          :class="{ 'cb-dropzone-over': dragOver }"
          @dragover.prevent="mode === 'import' && (dragOver = true)"
          @dragleave="dragOver = false"
          @drop.prevent="onImportFileDrop"
        >
          <textarea
            class="cb-textarea"
            v-model="text"
            :readonly="mode === 'export'"
            :placeholder="$t('play.custom_import_placeholder')"
            rows="8"
          ></textarea>
        </div>

        <!-- Import live preview & options -->
        <template v-if="mode === 'import'">
          <div v-if="importPreview.ok" class="cb-modal-preview">
            {{ importPreview.summary }}
          </div>
          <div v-else-if="text.trim()" class="cb-modal-error">
            {{ importPreview.error }}
          </div>

          <div v-if="importPreview.ok && importPreview.profiles.length === 1" class="cb-import-options">
            <div class="cb-ins-row">
              <label class="cb-ins-label">{{ $t('play.custom_profile_name') }}</label>
              <input
                type="text"
                class="cb-input"
                v-model="importName"
                maxlength="40"
                :placeholder="importPreview.profiles[0].name"
              />
            </div>
            <div class="cb-ins-row">
              <span class="cb-ins-label">{{ $t('play.custom_import_strategy') }}</span>
              <div class="cb-seg">
                <button
                  type="button"
                  class="cb-seg-btn"
                  :class="{ active: importStrategy === 'new' }"
                  @click="importStrategy = 'new'"
                >
                  {{ $t('play.custom_import_as_new') }}
                </button>
                <button
                  type="button"
                  class="cb-seg-btn"
                  :class="{ active: importStrategy === 'replace' }"
                  @click="importStrategy = 'replace'"
                >
                  {{ $t('play.custom_import_replace_current') }}
                </button>
              </div>
            </div>
          </div>
        </template>

        <div v-if="error" class="cb-modal-error">{{ error }}</div>

        <div class="cb-modal-footer">
          <template v-if="mode === 'export'">
            <button type="button" class="cb-tbtn" @click="emit('close')">
              {{ $t('play.custom_close') }}
            </button>
            <button type="button" class="cb-tbtn cb-tbtn-accent" @click="copyExportJson">
              <Copy :size="13" />
              <span>{{ $t('play.custom_copy_json') }}</span>
            </button>
            <button type="button" class="cb-tbtn cb-tbtn-done" @click="downloadExportJson">
              <Download :size="13" />
              <span>{{ $t('play.custom_download_json') }}</span>
            </button>
          </template>
          <template v-else>
            <label class="cb-tbtn" style="margin: 0; margin-right: auto">
              <Upload :size="13" />
              <span>{{ $t('play.custom_load_file') }}</span>
              <input type="file" accept=".json,application/json" style="display: none" @change="onImportFileChange" />
            </label>
            <button type="button" class="cb-tbtn" @click="emit('close')">
              {{ $t('play.custom_cancel_edit') }}
            </button>
            <button
              type="button"
              class="cb-tbtn cb-tbtn-done"
              :disabled="!importPreview.ok"
              @click="commitImportJson"
            >
              <Check :size="13" />
              <span>{{ $t('play.custom_apply_import') }}</span>
            </button>
          </template>
        </div>
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import { Check, Copy, Download, Upload, X } from 'lucide-vue-next';
import {
  MAX_IMPORT_JSON_BYTES,
  exportAllProfilesJson,
  exportProfileJson,
  parseImportedProfilesJson,
} from './custom_buttons.js';

const props = defineProps({
  open: { type: Boolean, default: false },
  initialMode: { type: String, default: 'export' },
  initialTargetId: { type: String, default: null },
  state: { type: Object, required: true },
  activeProfile: { type: Object, default: null },
});

const emit = defineEmits(['close', 'apply-import', 'toast']);
const { t } = useI18n();

const mode = ref('export');
const exportScope = ref('current');
const exportProfileId = ref(null);
const text = ref('');
const error = ref('');
const dragOver = ref(false);
const importName = ref('');
const importStrategy = ref('new');

function refreshExportText() {
  if (exportScope.value === 'all') {
    text.value = exportAllProfilesJson(props.state);
    return;
  }
  const target =
    props.state.profiles.find((p) => p.id === exportProfileId.value) || props.activeProfile;
  text.value = target ? exportProfileJson(target) : '';
}

function initFromProps() {
  mode.value = props.initialMode || 'export';
  error.value = '';
  dragOver.value = false;
  importName.value = '';
  importStrategy.value = 'new';

  if (mode.value === 'export') {
    if (props.initialTargetId === '__all__') {
      exportScope.value = 'all';
      exportProfileId.value = null;
    } else {
      exportScope.value = 'current';
      exportProfileId.value = props.initialTargetId || props.activeProfile?.id || null;
    }
    refreshExportText();
  } else {
    text.value = '';
  }
}

watch(
  () => [props.open, props.initialMode, props.initialTargetId],
  ([isOpen]) => {
    if (isOpen) {
      initFromProps();
    }
  },
  { immediate: true }
);

const exportSummaryText = computed(() => {
  if (exportScope.value === 'all') {
    const totalBtns = props.state.profiles.reduce((sum, p) => sum + (p.buttons?.length || 0), 0);
    return t('play.custom_export_all_summary', {
      profiles: props.state.profiles.length,
      buttons: totalBtns,
    });
  }
  const target =
    props.state.profiles.find((p) => p.id === exportProfileId.value) || props.activeProfile;
  if (!target) return '';
  return t('play.custom_export_single_summary', {
    name: target.name,
    buttons: target.buttons?.length || 0,
  });
});

const importPreview = computed(() => {
  if (mode.value !== 'import') {
    return { ok: false, profiles: [], globalOpacity: null, summary: '', error: '' };
  }
  const raw = text.value.trim();
  if (!raw) {
    return { ok: false, profiles: [], globalOpacity: null, summary: '', error: '' };
  }
  try {
    const parsed = parseImportedProfilesJson(raw);
    const totalBtns = parsed.profiles.reduce((sum, p) => sum + p.buttons.length, 0);
    const summary =
      parsed.profiles.length === 1
        ? t('play.custom_import_preview_single', {
            name: parsed.profiles[0].name,
            buttons: totalBtns,
          })
        : t('play.custom_import_preview_multi', {
            profiles: parsed.profiles.length,
            buttons: totalBtns,
          });
    return {
      ok: true,
      parsed,
      profiles: parsed.profiles,
      globalOpacity: parsed.globalOpacity,
      summary,
      error: '',
    };
  } catch (err) {
    return { ok: false, profiles: [], globalOpacity: null, summary: '', error: err?.message || 'Invalid JSON' };
  }
});

watch(
  () => importPreview.value,
  (preview) => {
    if (mode.value === 'import' && preview.ok && preview.profiles.length === 1 && !importName.value) {
      importName.value = preview.profiles[0].name;
    }
  }
);

function switchTransferMode(nextMode) {
  mode.value = nextMode;
  error.value = '';
  dragOver.value = false;
  if (nextMode === 'export') {
    if (!exportProfileId.value) {
      exportProfileId.value = props.activeProfile?.id || null;
    }
    refreshExportText();
  } else {
    text.value = '';
    importName.value = '';
    importStrategy.value = 'new';
  }
}

function setExportScope(scope) {
  exportScope.value = scope;
  if (scope === 'current' && !exportProfileId.value) {
    exportProfileId.value = props.activeProfile?.id || null;
  }
  refreshExportText();
}

async function copyExportJson() {
  try {
    await navigator.clipboard.writeText(text.value);
    emit('toast', t('play.custom_json_copied'));
  } catch (_) {
    error.value = 'Clipboard write unavailable';
  }
}

function downloadExportJson() {
  let baseName = 'lumen-layouts-all';
  if (exportScope.value === 'current') {
    const target =
      props.state.profiles.find((p) => p.id === exportProfileId.value) || props.activeProfile;
    baseName = target?.name || 'lumen-layout';
  }
  const safeName = baseName.replace(/[^\w\u4e00-\u9fa5-]+/g, '_');
  const blob = new Blob([text.value], { type: 'application/json' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = `${safeName}.json`;
  a.click();
  URL.revokeObjectURL(url);
}

function loadImportFile(file) {
  if (!file) return;
  if (file.size > MAX_IMPORT_JSON_BYTES) {
    error.value = `Import file too large (max ${Math.round(MAX_IMPORT_JSON_BYTES / 1024)} KB)`;
    return;
  }
  const reader = new FileReader();
  reader.onload = () => {
    importName.value = '';
    text.value = String(reader.result || '');
    error.value = '';
  };
  reader.onerror = () => {
    error.value = 'Failed to read import file';
  };
  reader.readAsText(file);
}

function onImportFileChange(e) {
  const file = e.target.files?.[0];
  loadImportFile(file);
  e.target.value = '';
}

function onImportFileDrop(e) {
  dragOver.value = false;
  if (mode.value !== 'import') return;
  const file = e.dataTransfer?.files?.[0];
  if (file) {
    loadImportFile(file);
  }
}

function commitImportJson() {
  error.value = '';
  const preview = importPreview.value;
  if (!preview.ok || !preview.parsed) {
    error.value = preview.error || 'Invalid JSON';
    return;
  }
  emit('apply-import', {
    parsed: preview.parsed,
    importName: importName.value,
    importStrategy: importStrategy.value,
  });
}
</script>

<style scoped>
.cb-modal-backdrop {
  position: fixed;
  inset: 0;
  background: var(--play-surface-backdrop);
  z-index: var(--play-z-modal);
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 16px;
  pointer-events: auto;
  touch-action: none;
}

.cb-modal {
  width: min(500px, calc(100vw - 24px));
  max-height: calc(100vh - 36px);
  display: flex;
  flex-direction: column;
  border-radius: var(--play-radius-drawer);
  background: rgba(16, 19, 27, 0.95);
  border: 1px solid var(--play-border-strong);
  color: var(--play-text);
  box-shadow: var(--play-shadow-drawer);
  overflow: hidden;
  touch-action: manipulation;
}

.cb-modal-body {
  padding: 10px 12px 12px;
  display: flex;
  flex-direction: column;
  gap: 8px;
  overflow-y: auto;
}

.cb-modal-toolbar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  flex-wrap: wrap;
}

.cb-modal-summary {
  font-size: 11px;
  color: #93c5fd;
  background: rgba(59, 130, 246, 0.14);
  border: 1px solid rgba(96, 165, 250, 0.3);
  border-radius: 7px;
  padding: 5px 8px;
}

.cb-dropzone {
  border-radius: 8px;
  transition: box-shadow 120ms ease;
}

.cb-dropzone-over {
  box-shadow: 0 0 0 2px #38bdf8;
}

.cb-textarea {
  width: 100%;
  min-height: 150px;
  padding: 8px;
  border-radius: 8px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(2, 6, 23, 0.72);
  color: #e2e8f0;
  font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
  font-size: 11px;
  line-height: 1.45;
  resize: vertical;
  outline: none;
  cursor: text;
}

.cb-modal-preview {
  font-size: 11px;
  color: #86efac;
  background: rgba(22, 163, 74, 0.16);
  border: 1px solid rgba(74, 222, 128, 0.35);
  border-radius: 7px;
  padding: 5px 8px;
}

.cb-import-options {
  display: flex;
  flex-direction: column;
  gap: 6px;
  padding: 7px 8px;
  border-radius: 8px;
  background: rgba(255, 255, 255, 0.04);
  border: 1px solid rgba(255, 255, 255, 0.08);
}

.cb-modal-error {
  font-size: 11px;
  color: #fca5a5;
  background: rgba(220, 38, 38, 0.18);
  border: 1px solid rgba(248, 113, 113, 0.35);
  border-radius: 7px;
  padding: 5px 8px;
}

.cb-modal-footer {
  display: flex;
  align-items: center;
  justify-content: flex-end;
  gap: 6px;
  flex-wrap: wrap;
}

@media (max-width: 768px), (pointer: coarse) {
  .cb-textarea {
    font-size: 16px;
  }
}
</style>
