<template>
  <div class="play-res-picker" :class="`play-res-picker-${variant}`">
    <div v-if="showHeader" class="play-res-head">
      <span class="play-res-title">{{ $t('play.resolution') }}</span>
      <strong v-if="currentResolutionLabel" class="play-res-val">{{ currentResolutionLabel }}</strong>
    </div>

    <div class="play-res-presets">
      <button
        v-for="preset in presets"
        :key="preset.label"
        type="button"
        class="play-ui-chip play-ui-chip-compact"
        :class="{
          active:
            currentResolution?.width === preset.width &&
            currentResolution?.height === preset.height,
        }"
        @click="applyPreset(preset.width, preset.height)"
      >
        {{ preset.label }}
      </button>
    </div>

    <form class="play-res-form" @submit.prevent="submitCustom">
      <input
        type="number"
        inputmode="numeric"
        class="play-ui-input play-res-input"
        :min="RESOLUTION_MIN_WIDTH"
        :max="RESOLUTION_MAX_WIDTH"
        step="2"
        :aria-label="$t('play.custom_width')"
        :placeholder="$t('play.custom_width')"
        v-model.number="customWidth"
      />
      <span class="play-res-sep">×</span>
      <input
        type="number"
        inputmode="numeric"
        class="play-ui-input play-res-input"
        :min="RESOLUTION_MIN_HEIGHT"
        :max="RESOLUTION_MAX_HEIGHT"
        step="2"
        :aria-label="$t('play.custom_height')"
        :placeholder="$t('play.custom_height')"
        v-model.number="customHeight"
      />
      <button
        type="button"
        class="play-ui-chip play-ui-chip-compact"
        :title="$t('play.swap_resolution')"
        :aria-label="$t('play.swap_resolution')"
        @click="swapCustom"
      >
        <ArrowLeftRight :size="12" />
      </button>
      <button type="submit" class="play-ui-chip play-ui-chip-compact active">
        {{ $t('play.custom_apply_btn') }}
      </button>
    </form>

    <slot name="footer" />
  </div>
</template>

<script setup>
import { computed, ref, watch } from 'vue';
import { ArrowLeftRight } from 'lucide-vue-next';
import {
  RESOLUTION_MAX_HEIGHT,
  RESOLUTION_MAX_WIDTH,
  RESOLUTION_MIN_HEIGHT,
  RESOLUTION_MIN_WIDTH,
  sanitizeStreamResolution,
} from './play_settings.js';

const props = defineProps({
  currentResolution: { type: Object, default: null },
  fallbackWidth: { type: Number, default: 1920 },
  fallbackHeight: { type: Number, default: 1080 },
  active: { type: Boolean, default: true },
  variant: {
    type: String,
    default: 'drawer',
    validator: (v) => ['popover', 'drawer'].includes(String(v)),
  },
  presets: {
    type: /** @type {import('vue').PropType<Array<{ label: string, width: number, height: number }>>} */ (Array),
    default: () => [
      { label: '720p', width: 1280, height: 720 },
      { label: '1080p', width: 1920, height: 1080 },
      { label: '1440p', width: 2560, height: 1440 },
      { label: '4K', width: 3840, height: 2160 },
    ],
  },
  showHeader: { type: Boolean, default: true },
});

const emit = defineEmits(['apply']);

const customWidth = ref(1920);
const customHeight = ref(1080);

const currentResolutionLabel = computed(() => {
  const w = Number(props.currentResolution?.width || 0);
  const h = Number(props.currentResolution?.height || 0);
  return w > 0 && h > 0 ? `${w}×${h}` : '';
});

function syncDraft() {
  customWidth.value = Number(props.currentResolution?.width || props.fallbackWidth || 1920);
  customHeight.value = Number(props.currentResolution?.height || props.fallbackHeight || 1080);
}

watch(
  () => props.active,
  (isActive) => {
    if (isActive) {
      syncDraft();
    }
  },
  { immediate: true }
);

watch(
  () => [props.currentResolution?.width, props.currentResolution?.height],
  ([w, h]) => {
    if (w > 0 && h > 0 && !props.active) {
      customWidth.value = w;
      customHeight.value = h;
    }
  }
);

function applyPreset(width, height) {
  customWidth.value = width;
  customHeight.value = height;
  emit('apply', { width, height });
}

function swapCustom() {
  const prev = customWidth.value;
  customWidth.value = customHeight.value;
  customHeight.value = prev;
}

function submitCustom() {
  const safe = sanitizeStreamResolution(customWidth.value, customHeight.value);
  if (!safe) return;
  customWidth.value = safe.width;
  customHeight.value = safe.height;
  emit('apply', safe);
}
</script>

<style scoped>
.play-res-picker {
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.play-res-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.play-res-picker-popover .play-res-title {
  font-size: 11px;
  font-weight: 600;
  color: var(--play-text-secondary);
}

.play-res-val {
  font-size: 11px;
  color: var(--play-text-secondary);
  font-variant-numeric: tabular-nums;
}

.play-res-presets {
  display: flex;
  flex-wrap: wrap;
  gap: 5px;
}

.play-res-picker-popover .play-res-presets {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 4px;
}

.play-res-form {
  display: flex;
  align-items: center;
  gap: 5px;
}

.play-res-input {
  width: 68px;
  min-width: 0;
  flex: 1 1 64px;
  text-align: center;
  font-variant-numeric: tabular-nums;
}

.play-res-sep {
  font-size: 12px;
  color: var(--play-text-muted);
  flex-shrink: 0;
}
</style>
