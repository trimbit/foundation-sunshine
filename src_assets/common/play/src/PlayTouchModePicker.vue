<template>
  <div class="play-touch-picker" :class="`play-touch-picker-${variant}`">
    <template v-if="variant === 'popover'">
      <div class="play-touch-head">
        <span class="play-touch-title">{{ $t('play.touch_mode') }}</span>
      </div>
      <div class="play-touch-options">
        <button
          v-for="opt in TOUCH_OPTIONS"
          :key="opt.id"
          type="button"
          class="play-touch-option"
          :class="{ active: mode === opt.id }"
          @click="emit('select', opt.id)"
        >
          <component :is="opt.icon" :size="15" />
          <span class="play-touch-option-text">{{ $t(opt.i18nKey) }}</span>
          <Check v-if="mode === opt.id" :size="13" class="play-touch-check" />
        </button>
      </div>
      <div v-if="showSensitivity && mode === 'trackpad'" class="play-touch-sub">
        <div class="play-touch-head">
          <span class="play-touch-subtitle">{{ $t('play.trackpad_sensitivity') }}</span>
          <span class="play-touch-val">{{ formattedSensitivity }}×</span>
        </div>
        <input
          type="range"
          class="play-ui-range play-touch-range"
          min="0.6"
          max="3.0"
          step="0.1"
          :value="sensitivity"
          @input="onSensitivityInput"
        />
      </div>
    </template>

    <template v-else>
      <div class="play-touch-chips">
        <button
          v-for="opt in TOUCH_OPTIONS"
          :key="opt.id"
          type="button"
          class="play-ui-chip"
          :class="{ active: mode === opt.id }"
          @click="emit('select', opt.id)"
        >
          {{ $t(opt.i18nKey) }}
        </button>
      </div>
      <div v-if="showSensitivity && mode === 'trackpad'" class="play-touch-row">
        <span>{{ $t('play.trackpad_sensitivity') }}: <strong>{{ formattedSensitivity }}×</strong></span>
        <input
          type="range"
          class="play-ui-range play-touch-range-half"
          min="0.6"
          max="3.0"
          step="0.1"
          :value="sensitivity"
          @input="onSensitivityInput"
        />
      </div>
    </template>
  </div>
</template>

<script setup>
import { computed } from 'vue';
import { Check, Hand, Mouse, Smartphone } from 'lucide-vue-next';

const TOUCH_OPTIONS = [
  { id: 'ios', i18nKey: 'play.touch_ios', icon: Smartphone },
  { id: 'trackpad', i18nKey: 'play.touch_trackpad', icon: Mouse },
  { id: 'direct', i18nKey: 'play.touch_direct', icon: Hand },
];

const props = defineProps({
  mode: { type: String, default: 'ios' },
  sensitivity: { type: Number, default: 1.5 },
  variant: {
    type: String,
    default: 'drawer',
    validator: (v) => ['popover', 'drawer'].includes(String(v)),
  },
  showSensitivity: { type: Boolean, default: true },
});

const emit = defineEmits(['select', 'update:sensitivity']);

const formattedSensitivity = computed(() => Number(props.sensitivity || 1.5).toFixed(1));

function onSensitivityInput(event) {
  const input = /** @type {HTMLInputElement | null} */ (event?.target);
  if (input) emit('update:sensitivity', Number(input.value));
}
</script>

<style scoped>
.play-touch-picker {
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.play-touch-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.play-touch-title {
  font-size: 11px;
  font-weight: 600;
  color: var(--play-text-secondary);
}

.play-touch-subtitle {
  font-size: 11px;
  color: var(--play-text-muted);
}

.play-touch-val {
  font-size: 11px;
  color: var(--play-text-secondary);
  font-variant-numeric: tabular-nums;
}

.play-touch-options {
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.play-touch-range-half {
  width: 50%;
}

.play-touch-option {
  display: flex;
  align-items: center;
  gap: 8px;
  width: 100%;
  padding: 6px 8px;
  border-radius: var(--play-radius-control);
  border: 1px solid transparent;
  background: var(--play-surface-subtle);
  color: var(--play-text);
  font-size: 12px;
  text-align: left;
  cursor: pointer;
  transition: background-color 140ms ease, border-color 140ms ease;
}

@media (hover: hover) {
  .play-touch-option:hover:not(.active) {
    background: var(--play-surface-control-hover);
  }
}

.play-touch-option.active {
  background: var(--play-accent-soft);
  border-color: var(--play-accent-border);
  color: var(--play-accent-text);
}

.play-touch-option-text {
  flex: 1;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.play-touch-check {
  flex-shrink: 0;
}

.play-touch-sub {
  display: flex;
  flex-direction: column;
  gap: 4px;
  padding-top: 6px;
  border-top: 1px solid var(--play-border-subtle);
}

.play-touch-range {
  margin: 0;
  height: 18px;
}

.play-touch-chips {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.play-touch-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-top: 2px;
}
</style>
