<template>
  <Transition name="play-hud-pop">
    <div
      v-if="activePopover && hudState !== 'icon'"
      ref="popoverRef"
      class="play-hud-popover"
      :class="{ 'play-hud-popover-up': flipUp }"
      :style="anchorStyle"
      role="dialog"
      @mousedown.stop
      @pointerdown.stop
      @keydown.stop
      @keyup.stop
      @wheel.stop
    >
      <!-- 1. Audio Mini-Popover -->
      <template v-if="activePopover === 'audio'">
        <div class="play-pop-head">
          <span class="play-pop-title">{{ $t('play.hud_popover_audio') }}</span>
          <span class="play-pop-val">{{ form.muteAudio ? $t('play.off') : `${form.volume}%` }}</span>
        </div>
        <input
          type="range"
          class="play-ui-range play-pop-range"
          min="0"
          max="100"
          step="2"
          :value="form.volume"
          @input="onVolumeInput"
        />
        <div class="play-pop-chips">
          <button
            type="button"
            class="play-ui-chip"
            :class="{ active: form.muteAudio }"
            @click="emit('toggle-audio-mute')"
          >
            <VolumeX v-if="form.muteAudio" :size="13" />
            <Volume2 v-else :size="13" />
            <span>{{ $t('play.mute_audio') }}</span>
          </button>
          <button
            v-if="hasActiveMic"
            type="button"
            class="play-ui-chip"
            :class="{ active: micMuted }"
            @click="emit('toggle-mic-mute')"
          >
            <MicOff v-if="micMuted" :size="13" />
            <Mic v-else :size="13" />
            <span>{{ $t('play.mute_mic') }}</span>
          </button>
        </div>
      </template>

      <!-- 2. Stream / Bitrate Mini-Popover -->
      <template v-else-if="activePopover === 'stream'">
        <PlayBitrateControl
          variant="popover"
          :model-value="liveBitrateMbps"
          :presets="HUD_BITRATE_PRESETS"
          :min-mbps="streamLimits.minBitrateMbps"
          :max-mbps="streamLimits.maxBitrateMbps"
          @update:model-value="emit('update:liveBitrateMbps', $event)"
          @commit="emit('commit-live-bitrate', $event)"
        />
        <div class="play-pop-chips">
          <button
            type="button"
            class="play-ui-chip"
            :class="{ active: form.enableAbr }"
            @click="emit('toggle-live-abr', !form.enableAbr)"
          >
            ABR
          </button>
          <button
            v-if="serverConfig?.capabilities?.adaptiveResolution"
            type="button"
            class="play-ui-chip"
            :class="{ active: form.enableAdaptiveResolution }"
            @click="emit('toggle-live-adaptive-resolution', !form.enableAdaptiveResolution)"
          >
            {{ $t('play.adaptive_resolution_chip') }}
          </button>
          <button
            type="button"
            class="play-ui-chip"
            @click="emit('request-idr')"
          >
            <RefreshCw :size="12" />
            <span>IDR</span>
          </button>
          <button
            type="button"
            class="play-ui-chip"
            @click="emit('switch-popover', 'resolution')"
          >
            <Monitor :size="12" />
            <span>{{ hudResolutionLabel || $t('play.resolution') }}</span>
          </button>
          <button
            type="button"
            class="play-ui-chip"
            :class="{ active: showPerfOverlay }"
            @click="emit('toggle-perf-overlay')"
          >
            <Activity :size="12" />
            <span>{{ $t('play.hud_stat_perf_short') }}</span>
          </button>
        </div>
      </template>

      <!-- 3. Touch Mode Picker Popover -->
      <template v-else-if="activePopover === 'touchMode'">
        <PlayTouchModePicker
          variant="popover"
          :mode="form.touchMode"
          :sensitivity="form.trackpadSensitivity"
          @select="emit('select-touch-mode', $event)"
          @update:sensitivity="form.trackpadSensitivity = $event"
        />
      </template>

      <!-- 4. Custom Buttons Popover -->
      <template v-else-if="activePopover === 'customButtons'">
        <div class="play-pop-head">
          <span class="play-pop-title">{{ $t('play.custom_buttons') }}</span>
          <button
            type="button"
            class="play-ui-chip play-ui-chip-compact"
            :class="{ active: customButtonsEnabled }"
            @click="emit('toggle-custom-buttons')"
          >
            {{ customButtonsEnabled ? $t('play.custom_enabled') : $t('play.custom_disabled') }}
          </button>
        </div>
        <div v-if="visibleCustomProfiles.length" class="play-pop-sub">
          <div class="play-pop-subtitle">{{ $t('play.custom_profile') }}</div>
          <div class="play-pop-chips">
            <button
              v-for="p in visibleCustomProfiles"
              :key="p.id"
              type="button"
              class="play-ui-chip"
              :class="{ active: customButtonsState.activeProfileId === p.id }"
              @click="emit('select-custom-profile', p.id)"
            >
              {{ p.name }}
            </button>
          </div>
        </div>
        <div v-if="customButtonsEnabled && activeProfileDocks.length > 0" class="play-pop-sub">
          <div class="play-pop-subtitle">{{ $t('play.custom_docks_title') }}</div>
          <div class="play-pop-chips">
            <button
              v-for="dock in activeProfileDocks"
              :key="dock.id"
              type="button"
              class="play-ui-chip play-ui-chip-compact"
              :class="{ active: Boolean(openCustomDockIds?.has(dock.id)) }"
              @click="toggleDock(dock)"
            >
              <PanelRight :size="12" />
              <span>{{ dock.label || $t('play.custom_drawer_preview') }}</span>
            </button>
          </div>
        </div>
        <div v-if="customButtonsState" class="play-pop-sub">
          <div class="play-pop-head">
            <span class="play-pop-subtitle">{{ $t('play.custom_global_opacity') }}</span>
            <span class="play-pop-val">{{ Math.round((customButtonsState.globalOpacity ?? 0.88) * 100) }}%</span>
          </div>
          <input
            type="range"
            class="play-ui-range play-pop-range"
            min="0.25"
            max="1"
            step="0.05"
            v-model.number="customButtonsState.globalOpacity"
          />
        </div>
        <div class="play-pop-chips play-pop-footer">
          <button
            type="button"
            class="play-ui-chip play-ui-chip-full"
            :class="{ active: customButtonsEditing }"
            @click="emit('enter-custom-buttons-edit')"
          >
            <Pencil :size="12" />
            <span>{{ $t('play.custom_edit_layout') }}</span>
          </button>
        </div>
      </template>

      <!-- 5. Resolution Picker & Custom WxH Mini-Popover -->
      <template v-else-if="activePopover === 'resolution'">
        <PlayResolutionPicker
          variant="popover"
          :active="activePopover === 'resolution'"
          :current-resolution="currentStreamResolution"
          :fallback-width="form.customWidth"
          :fallback-height="form.customHeight"
          @apply="emit('apply-live-resolution', $event)"
        >
          <template #footer>
            <div class="play-pop-chips play-pop-footer">
              <button
                type="button"
                class="play-ui-chip play-ui-chip-compact"
                @click="emit('fit-window-now')"
              >
                {{ $t('play.fit_window_now') }}<template v-if="windowResolution"> ({{ windowResolution.width }}×{{ windowResolution.height }})</template>
              </button>
              <button
                type="button"
                class="play-ui-chip play-ui-chip-compact"
                :class="{ active: form.dynamicResize }"
                @click="form.dynamicResize = !form.dynamicResize"
              >
                {{ $t('play.dynamic_resize') }}
              </button>
            </div>
          </template>
        </PlayResolutionPicker>
      </template>
    </div>
  </Transition>
</template>

<script setup>
import { computed, ref } from 'vue';
import {
  Activity,
  Mic,
  MicOff,
  Monitor,
  PanelRight,
  Pencil,
  RefreshCw,
  Volume2,
  VolumeX,
} from 'lucide-vue-next';
import PlayBitrateControl from './PlayBitrateControl.vue';
import PlayResolutionPicker from './PlayResolutionPicker.vue';
import PlayTouchModePicker from './PlayTouchModePicker.vue';
import { resolveHostStreamLimits } from './play_settings.js';

const HUD_BITRATE_PRESETS = [8, 15, 25, 40, 80];

const props = defineProps({
  activePopover: { type: String, default: null },
  hudState: { type: String, required: true },
  flipUp: { type: Boolean, default: false },
  anchorStyle: { type: Object, default: null },
  form: { type: Object, required: true },
  serverConfig: { type: Object, required: true },
  liveBitrateMbps: { type: Number, default: 20 },
  hudResolutionLabel: { type: String, default: '' },
  currentStreamResolution: { type: Object, required: true },
  windowResolution: { type: Object, default: null },
  showPerfOverlay: { type: Boolean, default: false },
  hasActiveMic: { type: Boolean, default: false },
  micMuted: { type: Boolean, default: false },
  customButtonsEnabled: { type: Boolean, default: false },
  customButtonsEditing: { type: Boolean, default: false },
  customButtonsState: { type: Object, default: null },
  openCustomDockIds: { type: Object, default: null },
  visibleCustomProfiles: {
    type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array),
    default: () => [],
  },
});

const streamLimits = computed(() => resolveHostStreamLimits(props.serverConfig));

const emit = defineEmits([
  'volume-change',
  'toggle-audio-mute',
  'toggle-mic-mute',
  'update:liveBitrateMbps',
  'commit-live-bitrate',
  'toggle-live-abr',
  'toggle-live-adaptive-resolution',
  'request-idr',
  'switch-popover',
  'toggle-perf-overlay',
  'select-touch-mode',
  'toggle-custom-buttons',
  'select-custom-profile',
  'enter-custom-buttons-edit',
  'apply-live-resolution',
  'fit-window-now',
]);

const popoverRef = ref(null);

function onVolumeInput(e) {
  const val = Number(e.target.value);
  if (Number.isFinite(val)) {
    props.form.volume = val;
    emit('volume-change');
  }
}

const activeProfileDocks = computed(() => {
  const st = props.customButtonsState;
  if (!st || !Array.isArray(st.profiles)) return [];
  const prof = st.profiles.find((p) => p.id === st.activeProfileId) || st.profiles[0];
  return Array.isArray(prof?.docks) ? prof.docks : [];
});

function toggleDock(dock) {
  if (!props.customButtonsState || !dock || !props.openCustomDockIds) return;
  props.customButtonsState.collapsed = false;
  if (props.openCustomDockIds.has(dock.id)) props.openCustomDockIds.delete(dock.id);
  else props.openCustomDockIds.add(dock.id);
}

function getEl() {
  return popoverRef.value;
}

defineExpose({ getEl });
</script>

<style scoped>
.play-hud-popover {
  pointer-events: auto;
  z-index: var(--play-z-popover);
  width: min(264px, calc(100vw - 16px));
  max-height: calc(100dvh - 80px);
  overflow-y: auto;
  padding: 10px 12px;
  border-radius: var(--play-radius-panel);
  background: rgba(16, 19, 27, 0.94);
  border: 1px solid var(--play-border-strong);
  box-shadow: var(--play-shadow-panel);
  color: var(--play-text);
  font-size: 12px;
  display: flex;
  flex-direction: column;
  gap: 8px;
  transform: translateX(var(--pop-offset-x, 0px));
  cursor: default;
  user-select: none;
}

.play-hud-pop-enter-active,
.play-hud-pop-leave-active {
  transition: opacity 140ms ease, transform 150ms cubic-bezier(0.22, 1, 0.36, 1);
}

.play-hud-pop-enter-from,
.play-hud-pop-leave-to {
  opacity: 0;
  transform: translateX(var(--pop-offset-x, 0px)) translateY(-6px) scale(0.97);
}

.play-hud-popover-up.play-hud-pop-enter-from,
.play-hud-popover-up.play-hud-pop-leave-to {
  transform: translateX(var(--pop-offset-x, 0px)) translateY(6px) scale(0.97);
}

.play-pop-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.play-pop-title {
  font-size: 12px;
  font-weight: 600;
  color: var(--play-text);
}

.play-pop-subtitle {
  font-size: 11px;
  color: var(--play-text-muted);
}

.play-pop-val {
  font-size: 11px;
  color: var(--play-text-secondary);
  font-variant-numeric: tabular-nums;
}

.play-pop-range {
  width: 100%;
  margin: 0;
}

.play-pop-chips {
  display: flex;
  flex-wrap: wrap;
  gap: 5px;
}

.play-pop-sub {
  padding-top: 6px;
  border-top: 1px solid var(--play-border-subtle);
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.play-pop-footer {
  padding-top: 4px;
  border-top: 1px solid var(--play-border-subtle);
}
</style>
