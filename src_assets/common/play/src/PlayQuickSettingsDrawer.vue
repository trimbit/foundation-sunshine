<template>
  <PlayDrawer
    ref="drawerRef"
    :open="open"
    :streaming="streaming"
    size="md"
    :title="$t('play.quick_settings')"
    @close="emit('close')"
  >
    <template #icon>
      <SlidersHorizontal :size="15" />
    </template>

    <!-- 4-Tab Segmented Subheader -->
    <template #subheader>
      <div class="play-qs-tabs" role="tablist">
        <button
          v-for="tab in TABS"
          :key="tab.id"
          type="button"
          role="tab"
          class="play-qs-tab"
          :class="{ active: activeTab === tab.id }"
          :aria-selected="activeTab === tab.id"
          @click="activeTab = tab.id"
        >
          <component :is="tab.icon" :size="13" />
          <span>{{ $t(tab.i18nKey) }}</span>
        </button>
      </div>
    </template>

    <!-- TAB 1: Media (Audio, Video, Bitrate, Display, Portrait Split Layout) -->
    <template v-if="activeTab === 'media'">
      <!-- Audio & Mic -->
      <div class="play-drawer-section">
        <div class="play-drawer-row">
          <span>{{ $t('play.volume') }}: <strong>{{ form.volume }}%</strong></span>
          <div class="play-drawer-inline">
            <button type="button" class="play-chip" :class="{ active: form.muteAudio }" @click="emit('toggle-audio-mute')">
              <VolumeX v-if="form.muteAudio" :size="13" />
              <Volume2 v-else :size="13" />
            </button>
            <button
              v-if="hasActiveMic"
              type="button"
              class="play-chip"
              :class="{ active: micMuted }"
              @click="emit('toggle-mic-mute')"
              :title="$t('play.mute_mic')"
            >
              <MicOff v-if="micMuted" :size="13" />
              <Mic v-else :size="13" />
            </button>
          </div>
        </div>
        <input type="range" class="play-ui-range" min="0" max="100" step="2" v-model.number="form.volume" @input="emit('volume-change')" />
      </div>

      <!-- Bitrate & ABR -->
      <div class="play-drawer-section">
        <PlayBitrateControl
          variant="drawer"
          :model-value="liveBitrateMbps"
          :presets="BITRATE_QUICK_PRESETS"
          :min-mbps="streamLimits.minBitrateMbps"
          :max-mbps="streamLimits.maxBitrateMbps"
          @update:model-value="emit('update:liveBitrateMbps', $event)"
          @commit="emit('commit-live-bitrate', $event)"
        >
          <template #header-end>
            <label class="play-toggle-inline">
              <input type="checkbox" :checked="form.enableAbr" @change="onAbrCheckboxChange" />
              <span>ABR</span>
            </label>
          </template>
        </PlayBitrateControl>
      </div>

      <!-- Live Resolution -->
      <div class="play-drawer-section">
        <PlayResolutionPicker
          variant="drawer"
          :active="open"
          :current-resolution="currentResolution"
          :fallback-width="form.customWidth"
          :fallback-height="form.customHeight"
          @apply="emit('apply-live-resolution', $event)"
        />
      </div>

      <!-- Display & Render -->
      <div class="play-drawer-section">
        <div class="play-drawer-chips">
          <button
            v-if="serverConfig.capabilities.adaptiveResolution"
            type="button"
            class="play-chip"
            :class="{ active: form.enableAdaptiveResolution }"
            @click="emit('toggle-live-adaptive-resolution', !form.enableAdaptiveResolution)"
          >
            {{ $t('play.adaptive_resolution_chip') }}
          </button>
          <button type="button" class="play-chip" :class="{ active: form.dynamicResize }" @click="form.dynamicResize = !form.dynamicResize">
            {{ $t('play.dynamic_resize') }}
          </button>
          <button type="button" class="play-chip" @click="emit('fit-window-now')">
            {{ $t('play.fit_window_now') }}
          </button>
          <button type="button" class="play-chip" :class="{ active: form.scaleMode === 'native' }" @click="emit('toggle-scale-mode')">
            1:1
          </button>
          <button type="button" class="play-chip" :class="{ active: webglActive }" @click="emit('toggle-renderer')">
            WebGL2
          </button>
          <button type="button" class="play-chip" :class="{ active: showPerfOverlay }" @click="emit('toggle-perf-overlay')">
            {{ $t('play.perf_overlay') }}
          </button>
          <button type="button" class="play-chip" @click="emit('request-idr')">
            <RefreshCw :size="12" class="play-chip-icon" />IDR
          </button>
        </div>
        <div v-if="form.scaleMode !== 'native'" class="play-drawer-sub">
          <div class="play-drawer-label">{{ $t('play.video_fit_mode') }}</div>
          <div class="play-drawer-chips">
            <button
              type="button"
              class="play-chip"
              :class="{ active: (form.videoFitMode || 'contain') === 'contain' }"
              @click="form.videoFitMode = 'contain'"
            >
              {{ $t('play.video_fit_contain') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.videoFitMode === 'cover' }"
              @click="form.videoFitMode = 'cover'"
            >
              {{ $t('play.video_fit_cover') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.videoFitMode === 'fill' }"
              @click="form.videoFitMode = 'fill'"
            >
              {{ $t('play.video_fit_fill') }}
            </button>
          </div>
        </div>
        <div v-if="webglActive" class="play-drawer-row play-drawer-sub">
          <span>{{ $t('play.sharpness') }}: <strong>{{ Math.round(form.sharpness * 100) }}%</strong></span>
          <input type="range" class="play-ui-range play-range-half" min="0" max="0.75" step="0.05" v-model.number="form.sharpness" @input="emit('sharpness-change')" />
        </div>
        <div v-if="serverConfig.capabilities.hidpiScale" class="play-drawer-sub">
          <div class="play-drawer-row play-drawer-row-tight">
            <span>
              {{ $t('play.scale') }}: <strong>{{ formatScaleLabel(liveScale) }}</strong>
              <span v-if="liveLogicalPreview" class="play-drawer-muted">
                ({{ liveLogicalPreview.width }}×{{ liveLogicalPreview.height }})
              </span>
            </span>
            <span v-if="scaleUpdating" class="play-drawer-meta">…</span>
            <span v-else-if="liveMaxHidpiScale < 1.995" class="play-drawer-meta">
              max {{ formatScaleLabel(liveMaxHidpiScale) }}
            </span>
          </div>
          <div class="play-drawer-chips">
            <button
              v-for="opt in HIDPI_SCALE_OPTIONS"
              :key="opt.value"
              type="button"
              class="play-chip"
              :class="{ active: Math.abs(liveScale - opt.value) < 0.005 }"
              :style="opt.value > liveMaxHidpiScale + 0.015 ? { opacity: 0.55 } : undefined"
              :disabled="scaleUpdating"
              @click="emit('select-live-scale', opt.value)"
            >
              {{ opt.label }}
            </button>
          </div>
        </div>
        <!-- Instant Hot-Switch: Jitter Buffer Mode -->
        <div class="play-drawer-sub">
          <div class="play-drawer-label">{{ $t('play.jitter_mode') }}</div>
          <div class="play-drawer-chips">
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.jitterMode === 'ultra' }"
              @click="form.jitterMode = 'ultra'"
            >
              {{ $t('play.jitter_ultra_short') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.jitterMode === 'balanced' }"
              @click="form.jitterMode = 'balanced'"
            >
              {{ $t('play.jitter_balanced_short') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.jitterMode === 'smooth' }"
              @click="form.jitterMode = 'smooth'"
            >
              {{ $t('play.jitter_smooth_short') }}
            </button>
          </div>
        </div>
      </div>

      <!-- Color & Video Profile (applies via fast in-place reconnect) -->
      <div class="play-drawer-section">
        <div class="play-drawer-row play-drawer-row-tight">
          <span>{{ $t('play.video_profile_section') }}</span>
          <strong v-if="liveVideoProfileLabel" class="play-drawer-val">{{ liveVideoProfileLabel }}</strong>
        </div>
        <div class="play-drawer-chips play-drawer-row-tight">
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.colorSpace === 'bt709' }"
            @click="form.colorSpace = 'bt709'"
          >
            Rec.709
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.colorSpace === 'p3' }"
            @click="form.colorSpace = 'p3'"
          >
            Display P3
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.colorSpace === 'bt2020' }"
            @click="form.colorSpace = 'bt2020'"
          >
            Rec.2020
          </button>
        </div>
        <div class="play-drawer-chips play-drawer-row-tight">
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.bitDepth === 8 }"
            @click="form.bitDepth = 8"
          >
            8-bit
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.bitDepth === 10 }"
            @click="form.bitDepth = 10"
          >
            10-bit
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.chromaSubsampling === '420' }"
            @click="form.chromaSubsampling = '420'"
          >
            4:2:0
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.chromaSubsampling === '444' }"
            @click="form.chromaSubsampling = '444'"
          >
            4:4:4
          </button>
        </div>
        <div class="play-drawer-chips">
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.hdrMode === 'sdr' }"
            @click="form.hdrMode = 'sdr'"
          >
            SDR
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.hdrMode === 'pq' }"
            @click="form.hdrMode = 'pq'"
          >
            HDR10
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.hdrMode === 'hlg' }"
            @click="form.hdrMode = 'hlg'"
          >
            HLG
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: !form.fullRange }"
            @click="form.fullRange = false"
          >
            {{ $t('play.color_range_limited_short') }}
          </button>
          <button
            type="button"
            class="play-chip play-chip-compact"
            :class="{ active: form.fullRange }"
            @click="form.fullRange = true"
          >
            {{ $t('play.color_range_full_short') }}
          </button>
        </div>
        <div v-if="streaming && videoProfilePendingReconnect" class="play-drawer-sub">
          <button type="button" class="play-chip active play-chip-full" @click="emit('apply-video-profile')">
            <RefreshCw :size="12" class="play-chip-icon" />{{ $t('play.apply_and_reconnect') }}
          </button>
        </div>
      </div>

      <!-- Host Display -->
      <div v-if="streaming || serverConfig.displays.length > 0" class="play-drawer-section">
        <div class="play-drawer-label-row">
          <div class="play-drawer-label">{{ $t('play.host_display') }}</div>
          <button
            type="button"
            class="play-drawer-inline-btn"
            :title="$t('play.refresh_displays')"
            :aria-label="$t('play.refresh_displays')"
            :disabled="displaysRefreshing"
            @click="emit('refresh-host-displays')"
          >
            <RefreshCw :size="11" :class="{ 'play-ui-spin': displaysRefreshing }" />
          </button>
        </div>
        <div class="play-drawer-chips">
          <button
            v-for="d in serverConfig.displays"
            :key="d.index"
            type="button"
            class="play-chip"
            :class="{ active: activeDisplayIndex === d.index }"
            :title="d.label && d.name && d.label !== d.name ? `#${d.index + 1} ${d.label} (${d.name})` : (d.label || d.name || `#${d.index + 1}`)"
            @click="emit('switch-host-display', d.index)"
          >
            <Monitor :size="12" class="play-chip-icon" />#{{ d.index + 1 }}<span v-if="d.label" class="play-chip-sub"> · {{ d.label }}</span>
          </button>
          <button
            v-if="streaming && serverConfig.displays.length === 0"
            type="button"
            class="play-chip"
            @click="emit('switch-host-display', 0)"
          >
            <Monitor :size="12" class="play-chip-icon" />#1
          </button>
        </div>
      </div>

      <!-- Background FPS Limit -->
      <div class="play-drawer-section">
        <div class="play-drawer-label">{{ $t('play.background_fps_mode') }}</div>
        <div class="play-drawer-chips">
          <button
            type="button"
            class="play-chip"
            :class="{ active: form.backgroundFpsMode === 'off' }"
            @click="form.backgroundFpsMode = 'off'"
          >
            {{ $t('play.background_fps_off') }}
          </button>
          <button
            type="button"
            class="play-chip"
            :class="{ active: form.backgroundFpsMode === 'hidden' }"
            @click="form.backgroundFpsMode = 'hidden'"
          >
            {{ $t('play.background_fps_hidden_short') }}
          </button>
          <button
            type="button"
            class="play-chip"
            :class="{ active: form.backgroundFpsMode === 'blur' }"
            @click="form.backgroundFpsMode = 'blur'"
          >
            {{ $t('play.background_fps_blur_short') }}
          </button>
        </div>
        <div v-if="form.backgroundFpsMode !== 'off'" class="play-drawer-chips play-drawer-sub">
          <button
            v-for="fpsVal in BACKGROUND_FPS_OPTIONS"
            :key="fpsVal"
            type="button"
            class="play-chip"
            :class="{ active: Number(form.backgroundFps) === fpsVal }"
            @click="form.backgroundFps = fpsVal"
          >
            {{ fpsVal }} FPS
          </button>
        </div>
      </div>

      <!-- Mobile Portrait Split Layout Toggle -->
      <div class="play-drawer-section play-drawer-section-last">
        <div class="play-drawer-row">
          <span>{{ $t('play.portrait_split_layout') }}</span>
          <button
            type="button"
            class="play-chip"
            :class="{ active: Boolean(form.portraitSplitLayout) }"
            @click="form.portraitSplitLayout = !form.portraitSplitLayout"
          >
            {{ form.portraitSplitLayout ? $t('play.custom_enabled') : $t('play.custom_disabled') }}
          </button>
        </div>
      </div>
    </template>

    <!-- TAB 2: Input & Touch -->
    <template v-else-if="activeTab === 'input'">
      <!-- Cursor Mode -->
      <div class="play-drawer-section">
        <div class="play-drawer-label">{{ $t('play.cursor_mode_label') }}</div>
        <div class="play-drawer-chips">
          <template v-if="serverConfig.capabilities.localCursor">
            <button
              type="button"
              class="play-chip"
              :class="{ active: effectiveCursorMode === 'remote' }"
              @click="emit('select-cursor-mode', 'remote')"
            >
              <MousePointer2 :size="12" class="play-chip-icon" />{{ $t('play.cursor_remote') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: effectiveCursorMode === 'local' }"
              :title="localCursorSupported || form.touchMode === 'trackpad' ? '' : $t('play.cursor_local_touch_hint')"
              @click="emit('select-cursor-mode', 'local')"
            >
              <MousePointer2 :size="12" class="play-chip-icon" />{{ $t('play.cursor_local_short') }}
            </button>
          </template>
          <template v-else>
            <button type="button" class="play-chip" :class="{ active: hostCursorEnabled }" @click="emit('toggle-host-cursor')">
              {{ $t('play.host_cursor') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: form.hideLocalCursor }"
              @click="form.hideLocalCursor = !form.hideLocalCursor"
            >
              {{ $t('play.hide_local_cursor') }}
            </button>
          </template>
        </div>
      </div>

      <!-- Mouse & Touch Mode -->
      <div class="play-drawer-section">
        <div class="play-drawer-label">{{ $t('play.mouse_and_touch_label') }}</div>
        <div class="play-drawer-chips">
          <button
            type="button"
            class="play-chip"
            :class="{ active: form.mouseMode === 'desktop' }"
            @click="form.mouseMode = 'desktop'"
          >
            Desktop
          </button>
          <button
            type="button"
            class="play-chip"
            :class="{ active: form.mouseMode === 'gaming' }"
            @click="form.mouseMode = 'gaming'"
          >
            Gaming
          </button>
        </div>
        <PlayTouchModePicker
          class="play-drawer-sub"
          variant="drawer"
          :mode="form.touchMode"
          :sensitivity="form.trackpadSensitivity"
          @select="onSelectTouchMode"
          @update:sensitivity="form.trackpadSensitivity = $event"
        />
      </div>

      <!-- Input Toggles -->
      <div class="play-drawer-section">
        <div class="play-drawer-chips">
          <button type="button" class="play-chip" :class="{ active: form.swapCtrlMeta }" @click="form.swapCtrlMeta = !form.swapCtrlMeta">
            {{ isMacHost ? 'Ctrl ⇄ Cmd' : 'Ctrl ⇄ Win' }}
          </button>
          <button type="button" class="play-chip" :class="{ active: form.swapMouseButtons }" @click="form.swapMouseButtons = !form.swapMouseButtons">
            {{ $t('play.swap_mouse_buttons') }}
          </button>
          <button type="button" class="play-chip" :class="{ active: form.reverseScroll }" @click="form.reverseScroll = !form.reverseScroll">
            {{ $t('play.reverse_scroll') }}
          </button>
          <button type="button" class="play-chip" :class="{ active: form.keyboardLift }" @click="form.keyboardLift = !form.keyboardLift">
            {{ $t('play.keyboard_lift') }}
          </button>
          <button v-if="viewportScale > 1.02" type="button" class="play-chip active" @click="emit('reset-viewport-zoom')">
            {{ $t('play.reset_zoom') }} ({{ viewportScale.toFixed(1) }}×)
          </button>
          <button type="button" class="play-chip" :class="{ active: form.muteOnFocusLoss }" @click="form.muteOnFocusLoss = !form.muteOnFocusLoss">
            {{ $t('play.mute_on_focus_loss') }}
          </button>
        </div>
      </div>

      <!-- Host Platform Shortcuts, Quick Actions & Disconnect -->
      <div class="play-drawer-section play-drawer-section-last">
        <div class="play-drawer-label">{{ $t('play.host_quick_actions') }}</div>
        <div class="play-drawer-chips">
          <template v-if="isMacHost">
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0xa2], 0x20, 0x02)">
              {{ $t('play.action_switch_ime') }}
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0x5b], 0x20, 0x08)">⌘ Space</button>
            <button
              type="button"
              class="play-chip"
              @click="emit('start-host-switcher', { label: '⌘ Tab', modifiers: [0x5b], vk: 0x09 })"
            >
              ⌘ Tab
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0x5b, 0xa4], 0x1b, 0x0c)">
              {{ $t('play.action_force_quit') }}
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0xa2, 0x5b], 0x51, 0x0a)">
              {{ $t('play.action_lock_screen') }}
            </button>
          </template>
          <template v-else>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0x5b], 0x20, 0x08)">
              {{ $t('play.action_switch_ime') }}
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0x5b], 0x44, 0x08)">
              {{ $t('play.action_show_desktop') }}
            </button>
            <button
              type="button"
              class="play-chip"
              @click="emit('start-host-switcher', { label: 'Alt+Tab', modifiers: [0xa4], vk: 0x09 })"
            >
              Alt+Tab
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-combo', [0xa2, 0xa0], 0x1b, 0x03)">
              {{ $t('play.action_task_manager') }}
            </button>
            <button type="button" class="play-chip" @click="emit('send-host-action', 'lock')">
              {{ $t('play.action_lock_screen') }}
            </button>
          </template>
          <button type="button" class="play-chip" @click="emit('send-host-action', 'wake_display')">
            {{ $t('play.action_wake_display') }}
          </button>
          <button type="button" class="play-chip" @click="emit('send-host-action', 'sleep_display')">
            {{ $t('play.action_sleep_display') }}
          </button>
          <button
            type="button"
            class="play-chip"
            :class="{ 'play-chip-danger': sleepArmed }"
            :title="sleepArmed ? $t('play.action_sleep_confirm') : $t('play.action_sleep_host')"
            @click="onConfirmSleepHost"
          >
            {{ sleepArmed ? $t('play.action_sleep_confirm') : $t('play.action_sleep_host') }}
          </button>
          <button type="button" class="play-chip" @click="emit('tap-key', 0x1b)">Esc</button>
          <button type="button" class="play-chip" @click="emit('tap-key', 0x09)">Tab</button>
          <button type="button" class="play-chip play-chip-danger" @click="emit('disconnect')">
            <PhoneOff :size="12" class="play-chip-icon" />{{ $t('play.disconnect') }}
          </button>
          <button
            type="button"
            class="play-chip play-chip-danger"
            :disabled="disconnectingAll"
            @click="emit('disconnect-all')"
            :title="$t('play.disconnect_all_hint')"
          >
            <Power :size="12" class="play-chip-icon" />{{ disconnectingAll ? $t('play.disconnecting_all') : $t('play.disconnect_all') }}
          </button>
        </div>
        <div class="play-drawer-hint play-drawer-sub">
          Ctrl+Alt+Shift + Q(Quit) · S(Stats) · Z(Lock) · X(Full) · M(Mouse) · D(Menu)
        </div>
      </div>
    </template>

    <!-- TAB 3: Custom Virtual Buttons -->
    <template v-else-if="activeTab === 'buttons'">
      <div class="play-drawer-section">
        <div class="play-drawer-row">
          <span>{{ $t('play.custom_buttons') }}</span>
          <div class="play-drawer-inline">
            <button
              type="button"
              class="play-chip"
              :class="{ active: customButtonsState.enabled }"
              @click="emit('toggle-custom-buttons')"
            >
              {{ customButtonsState.enabled ? $t('play.custom_enabled') : $t('play.custom_disabled') }}
            </button>
            <button
              type="button"
              class="play-chip"
              :class="{ active: customButtonsEditing }"
              @click="emit('open-custom-buttons-edit')"
            >
              {{ $t('play.custom_edit_layout') }}
            </button>
          </div>
        </div>
      </div>

      <div class="play-drawer-section">
        <div class="play-drawer-label">{{ $t('play.custom_profile') }}</div>
        <div class="play-drawer-chips">
          <button
            v-for="p in visibleCustomProfiles"
            :key="p.id"
            type="button"
            class="play-chip"
            :class="{ active: customButtonsState.activeProfileId === p.id }"
            @click="emit('select-custom-profile', p.id)"
          >
            {{ p.name }}
          </button>
        </div>
        <div class="play-drawer-chips play-drawer-sub">
          <button type="button" class="play-chip" @click="emit('open-custom-profile-manager')">
            {{ $t('play.custom_manage_profiles') }}
          </button>
          <button type="button" class="play-chip" @click="emit('open-custom-transfer', 'import')">
            {{ $t('play.custom_import_export_short') }}
          </button>
        </div>
      </div>

      <div class="play-drawer-section play-drawer-section-last">
        <div class="play-drawer-row">
          <span>{{ $t('play.custom_global_opacity') }}: <strong>{{ Math.round(customButtonsState.globalOpacity * 100) }}%</strong></span>
        </div>
        <input
          type="range"
          class="play-ui-range"
          min="0.25"
          max="1"
          step="0.05"
          :disabled="!customButtonsState.enabled"
          v-model.number="customButtonsState.globalOpacity"
        />
      </div>
    </template>

    <!-- TAB 4: Embedded HUD Toolbar & Appearance Customizer -->
    <template v-else>
      <HudCustomizerBody
        :config="hudConfig"
        :streaming="streaming"
        :hud-state="hudState"
        :has-custom-pos="hasCustomHudPos"
        :is-mac-host="isMacHost"
        :show-reset-button="true"
        :show-hidden-tag="true"
        @set-hud-state="emit('set-hud-state', $event)"
        @reset-position="emit('reset-hud-position')"
        @reset-defaults="emit('reset-hud-defaults')"
      />
    </template>
  </PlayDrawer>
</template>

<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue';
import {
  Gamepad2,
  LayoutGrid,
  Mic,
  MicOff,
  Monitor,
  MousePointer2,
  Palette,
  PhoneOff,
  Power,
  RefreshCw,
  SlidersHorizontal,
  Tv,
  Volume2,
  VolumeX,
} from 'lucide-vue-next';
import PlayDrawer from './PlayDrawer.vue';
import HudCustomizerBody from './HudCustomizerBody.vue';
import PlayBitrateControl from './PlayBitrateControl.vue';
import PlayResolutionPicker from './PlayResolutionPicker.vue';
import PlayTouchModePicker from './PlayTouchModePicker.vue';
import { getVisibleProfilesForPlatform } from './custom_buttons.js';
import {
  BACKGROUND_FPS_OPTIONS,
  HIDPI_SCALE_OPTIONS,
  computeMacOsMaxHidpiScale,
  formatScaleLabel,
  resolveHostStreamLimits,
} from './play_settings.js';

const BITRATE_QUICK_PRESETS = [5, 10, 20, 40, 80, 150, 300];

const TABS = [
  { id: 'media', i18nKey: 'play.qs_tab_media', icon: Tv },
  { id: 'input', i18nKey: 'play.qs_tab_input', icon: Gamepad2 },
  { id: 'buttons', i18nKey: 'play.qs_tab_buttons', icon: LayoutGrid },
  { id: 'toolbar', i18nKey: 'play.qs_tab_toolbar', icon: Palette },
];

const props = defineProps({
  open: { type: Boolean, default: false },
  streaming: { type: Boolean, default: true },
  initialTab: { type: String, default: 'media' },
  form: { type: Object, required: true },
  serverConfig: { type: Object, required: true },
  hudConfig: { type: Object, required: true },
  hudState: { type: String, required: true },
  hasCustomHudPos: { type: Boolean, default: false },
  customButtonsState: { type: Object, required: true },
  customButtonsEditing: { type: Boolean, default: false },
  isMacHost: { type: Boolean, default: true },
  liveBitrateMbps: { type: Number, default: 20 },
  liveScale: { type: Number, default: 1.0 },
  liveLogicalPreview: { type: Object, default: null },
  negotiated: { type: Object, default: null },
  currentResolution: { type: Object, default: null },
  windowResolution: { type: Object, default: null },
  scaleUpdating: { type: Boolean, default: false },
  hasActiveMic: { type: Boolean, default: false },
  micMuted: { type: Boolean, default: false },
  activeDisplayIndex: { type: Number, default: -1 },
  displaysRefreshing: { type: Boolean, default: false },
  effectiveCursorMode: { type: String, default: 'remote' },
  localCursorSupported: { type: Boolean, default: true },
  hostCursorEnabled: { type: Boolean, default: true },
  webglActive: { type: Boolean, default: false },
  showPerfOverlay: { type: Boolean, default: false },
  viewportScale: { type: Number, default: 1 },
  disconnectingAll: { type: Boolean, default: false },
});

const streamLimits = computed(() => resolveHostStreamLimits(props.serverConfig));

const liveMaxHidpiScale = computed(() => {
  if (!props.isMacHost || !props.currentResolution) return 2.0;
  return computeMacOsMaxHidpiScale(props.currentResolution.width, props.currentResolution.height);
});

const emit = defineEmits([
  'close',
  'toggle-audio-mute',
  'toggle-mic-mute',
  'volume-change',
  'update:liveBitrateMbps',
  'commit-live-bitrate',
  'toggle-live-abr',
  'toggle-live-adaptive-resolution',
  'apply-live-resolution',
  'fit-window-now',
  'toggle-scale-mode',
  'toggle-renderer',
  'toggle-perf-overlay',
  'request-idr',
  'sharpness-change',
  'select-live-scale',
  'apply-video-profile',
  'switch-host-display',
  'refresh-host-displays',
  'select-cursor-mode',
  'select-touch-mode',
  'toggle-host-cursor',
  'reset-viewport-zoom',
  'toggle-custom-buttons',
  'open-custom-buttons-edit',
  'select-custom-profile',
  'open-custom-profile-manager',
  'open-custom-transfer',
  'reset-hud-position',
  'reset-hud-defaults',
  'set-hud-state',
  'send-host-combo',
  'start-host-switcher',
  'send-host-action',
  'tap-key',
  'disconnect',
  'disconnect-all',
]);

function onAbrCheckboxChange(event) {
  const next = Boolean(event.target.checked);
  // Keep DOM state synced to confirmed host state until the ABR acknowledgement arrives.
  event.target.checked = Boolean(props.form.enableAbr);
  emit('toggle-live-abr', next);
}

const drawerRef = ref(null);
const activeTab = ref(TABS.some((t) => t.id === props.initialTab) ? props.initialTab : 'media');
const liveVideoProfileLabel = computed(() => {
  const n = props.negotiated;
  if (!n) return '';
  const cs = n.colorSpace === 'p3' ? 'P3' : n.colorSpace === 'bt2020' ? 'BT.2020' : '709';
  const hdr = n.hdrMode === 'pq' ? ' HDR10' : n.hdrMode === 'hlg' ? ' HLG' : '';
  const bit = n.bitDepth || 8;
  const chroma = n.chromaSubsampling === '444' ? '4:4:4' : '4:2:0';
  return `${bit}b ${chroma} ${cs}${hdr}`;
});
const videoProfilePendingReconnect = computed(() => {
  const n = props.negotiated;
  if (!n) return false;
  return (
    (props.form.colorSpace || 'bt709') !== (n.colorSpace || 'bt709') ||
    (props.form.bitDepth || 8) !== (n.bitDepth || 8) ||
    (props.form.chromaSubsampling || '420') !== (n.chromaSubsampling || '420') ||
    (props.form.hdrMode || 'sdr') !== (n.hdrMode || 'sdr') ||
    Boolean(props.form.fullRange) !== Boolean(n.fullRange)
  );
});
const sleepArmed = ref(false);
let sleepArmTimer = null;

function clearSleepArm() {
  if (sleepArmTimer) {
    clearTimeout(sleepArmTimer);
    sleepArmTimer = null;
  }
  sleepArmed.value = false;
}

watch(
  () => props.open,
  (isOpen) => {
    if (!isOpen) clearSleepArm();
  }
);

onBeforeUnmount(clearSleepArm);

watch(
  () => props.initialTab,
  (next) => {
    if (TABS.some((t) => t.id === next)) {
      activeTab.value = next;
    }
  }
);

function setActiveTab(tabId) {
  if (TABS.some((t) => t.id === tabId)) {
    activeTab.value = tabId;
  }
}

function onSelectTouchMode(mode) {
  props.form.touchMode = mode;
  emit('select-touch-mode', mode);
}

function onConfirmSleepHost() {
  if (!sleepArmed.value) {
    sleepArmed.value = true;
    clearTimeout(sleepArmTimer);
    sleepArmTimer = setTimeout(() => {
      sleepArmTimer = null;
      sleepArmed.value = false;
    }, 4000);
    return;
  }
  clearSleepArm();
  emit('send-host-action', 'sleep');
}

const visibleCustomProfiles = computed(() =>
  getVisibleProfilesForPlatform(props.customButtonsState?.profiles || [], props.serverConfig?.platform || '')
);

function containsNode(node) {
  return Boolean(drawerRef.value?.containsNode?.(node));
}

defineExpose({
  containsNode,
  setActiveTab,
});
</script>

<style scoped>
/* ---------- Segmented 4-Tab Bar ---------- */
.play-qs-tabs {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 4px;
  padding: 6px 10px;
  background: rgba(255, 255, 255, 0.02);
}

.play-qs-tab {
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

.play-qs-tab span {
  overflow: hidden;
  text-overflow: ellipsis;
}

@media (hover: hover) {
  .play-qs-tab:hover:not(.active) {
    background: var(--play-surface-control);
    color: var(--play-text);
  }
}

.play-qs-tab.active {
  background: var(--play-accent-soft);
  border-color: var(--play-accent-border);
  color: var(--play-text);
}

/* ---------- Sections & Shared Controls ---------- */
.play-drawer-section {
  padding-bottom: 10px;
  border-bottom: 1px solid var(--play-border-subtle);
}

.play-drawer-section-last {
  border-bottom: none;
  padding-bottom: 0;
}

.play-drawer-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  margin-bottom: 4px;
}

.play-drawer-label {
  font-size: 11px;
  color: var(--play-text-muted);
  margin-bottom: 6px;
}

.play-drawer-label-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  margin-bottom: 6px;
}

.play-drawer-label-row .play-drawer-label {
  margin-bottom: 0;
}

.play-drawer-inline-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 22px;
  height: 22px;
  padding: 0;
  border: 1px solid var(--play-border);
  border-radius: 6px;
  background: transparent;
  color: var(--play-text-muted);
  cursor: pointer;
  transition: color 0.15s ease, border-color 0.15s ease, background 0.15s ease;
}

.play-drawer-inline-btn:hover:not(:disabled) {
  color: var(--play-text);
  border-color: var(--play-border-hover, var(--play-border));
  background: var(--play-surface-hover, rgba(255, 255, 255, 0.06));
}

.play-drawer-inline-btn:disabled {
  opacity: 0.55;
  cursor: default;
}

.play-chip-sub {
  max-width: 110px;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
  opacity: 0.85;
}

.play-drawer-chips {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.play-chip {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  padding: 4px 9px;
  border-radius: var(--play-radius-control);
  border: 1px solid var(--play-border-strong);
  background: var(--play-surface-control);
  color: var(--play-text);
  font-size: 11px;
  cursor: pointer;
  transition: background-color 140ms ease, border-color 140ms ease, opacity 140ms ease;
}

.play-chip-compact {
  padding: 3px 7px;
  font-size: 10px;
}

@media (hover: hover) {
  .play-chip:hover:not(.active):not(:disabled) {
    background: var(--play-surface-control-hover);
  }
}

.play-chip.active {
  background: var(--play-accent-bg);
  border-color: var(--play-accent-border);
  color: var(--play-accent-fg);
}

.play-chip-danger {
  background: var(--play-danger-bg);
  border-color: var(--play-danger-border);
  color: #ffffff;
}

@media (hover: hover) {
  .play-chip-danger:hover:not(:disabled) {
    background: var(--play-danger-hover);
  }
}

.play-chip:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.play-toggle-inline {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  cursor: pointer;
  font-size: 11px;
}

.play-drawer-hint {
  font-size: 10px;
  color: #94a3b8;
  line-height: 1.4;
}

.play-drawer-inline {
  display: flex;
  align-items: center;
  gap: 4px;
}

.play-drawer-sub {
  margin-top: 8px;
}

.play-drawer-row-tight {
  margin-bottom: 4px;
}

.play-drawer-muted {
  color: var(--play-text-muted);
  margin-left: 4px;
}

.play-drawer-meta {
  font-size: 11px;
  color: var(--play-text-muted);
}

.play-drawer-val {
  font-size: 11px;
}

.play-range-half {
  width: 50%;
}

.play-chip-full {
  width: 100%;
}

.play-chip-icon {
  margin-right: 4px;
}

/* ---------- Mobile Landscape & Coarse Pointer ---------- */
@media (max-height: 500px) {
  .play-qs-tabs {
    padding: 4px 8px;
  }

  .play-qs-tab {
    padding: 4px 4px;
    font-size: 10px;
  }

  .play-drawer-section {
    padding-bottom: 7px;
  }
}

@media (pointer: coarse) {
  .play-qs-tab {
    min-height: 34px;
    font-size: 12px;
  }

  .play-chip {
    min-height: 32px;
    padding: 5px 10px;
    font-size: 12px;
  }
}
</style>
