<template>
  <!-- Embedded JSON Import / Export Panel (rendered inline inside unified editor Profiles tab) -->
  <div v-if="open" class="cb-transfer-inline">
    <div class="cb-transfer-head">
      <button type="button" class="cb-tbtn" @click="emit('close')">
        <ChevronLeft :size="13" />
        <span>{{ $t('play.custom_back_to_profiles') }}</span>
      </button>
      <span class="cb-transfer-title">{{ $t('play.custom_import_export') }}</span>
    </div>

    <div class="cb-transfer-body">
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
          rows="7"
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
          <label class="cb-tbtn cb-file-label">
            <Upload :size="13" />
            <span>{{ $t('play.custom_load_file') }}</span>
            <input type="file" accept=".json,application/json" style="display: none" @change="onImportFileChange" />
          </label>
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
</template>

<script setup>
import { computed, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import { Check, ChevronLeft, Copy, Download, Upload } from 'lucide-vue-next';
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
  let baseName = 'mizar-layouts-all';
  if (exportScope.value === 'current') {
    const target =
      props.state.profiles.find((p) => p.id === exportProfileId.value) || props.activeProfile;
    baseName = target?.name || 'mizar-layout';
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
.cb-transfer-inline {
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.cb-transfer-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding-bottom: 6px;
  border-bottom: 1px solid rgba(255, 255, 255, 0.08);
}

.cb-transfer-title {
  font-size: 11.5px;
  font-weight: 700;
  color: var(--play-text);
}

.cb-transfer-body {
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.cb-modal-toolbar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
  flex-wrap: wrap;
}

.cb-modal-summary {
  font-size: 11px;
  color: #cbd5e1;
  background: rgba(255, 255, 255, 0.04);
  border: 1px solid rgba(255, 255, 255, 0.08);
  border-radius: 7px;
  padding: 6px 8px;
}

.cb-dropzone {
  border-radius: 9px;
  border: 1px dashed rgba(255, 255, 255, 0.18);
  transition: border-color 120ms ease, background-color 120ms ease;
}

.cb-dropzone-over {
  border-color: var(--play-accent);
  background: var(--play-accent-subtle);
}

.cb-textarea {
  width: 100%;
  box-sizing: border-box;
  border-radius: 8px;
  border: none;
  background: rgba(2, 6, 23, 0.55);
  color: #e2e8f0;
  font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
  font-size: 11px;
  line-height: 1.45;
  padding: 8px;
  resize: vertical;
  outline: none;
  user-select: text;
  -webkit-user-select: text;
}

.cb-modal-preview {
  font-size: 11px;
  color: #86efac;
  background: rgba(22, 163, 74, 0.14);
  border: 1px solid rgba(134, 239, 172, 0.35);
  border-radius: 7px;
  padding: 6px 8px;
}

.cb-import-options {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding: 8px;
  border-radius: 8px;
  border: 1px solid rgba(255, 255, 255, 0.1);
  background: rgba(255, 255, 255, 0.03);
}

.cb-modal-error {
  color: #fca5a5;
  font-size: 11px;
  background: rgba(220, 38, 38, 0.14);
  border: 1px solid rgba(252, 165, 165, 0.35);
  border-radius: 7px;
  padding: 6px 8px;
}

.cb-modal-footer {
  display: flex;
  justify-content: flex-end;
  gap: 6px;
  flex-wrap: wrap;
}

.cb-file-label {
  margin: 0;
  margin-right: auto;
}

@media (max-width: 768px), (pointer: coarse) {
  .cb-textarea {
    font-size: 16px;
  }
}
</style>
