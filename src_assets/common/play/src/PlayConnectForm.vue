<template>
  <div class="play-setup-wrap mz-stack">
    <section class="mz-card play-setup-card">
      <div class="play-setup-head">
        <div class="play-setup-title-wrap">
          <MonitorPlay :size="19" class="play-setup-title-icon" />
          <h2 class="play-setup-title">{{ $t('play.title') }}</h2>
        </div>
        <div class="play-setup-head-actions">
          <button
            v-if="serverConfig.capabilities.fileTransfer"
            type="button"
            class="mz-btn mz-btn-sm"
            @click="emit('toggle-file-drawer')"
            :title="$t('play.file_transfer')"
          >
            <FolderUp :size="14" />
            <span>{{ $t('play.file_transfer') }}</span>
            <span v-if="activeFileUploads > 0" class="mz-pill info tabular play-badge-compact">
              {{ activeFileUploads }}
            </span>
          </button>
          <button
            type="button"
            class="mz-btn mz-btn-sm mz-btn-icon"
            :disabled="loadingConfig"
            @click="emit('load-config')"
            :title="$t('play.refresh_config')"
          >
            <RefreshCw :size="14" :class="{ 'play-ui-spin': loadingConfig }" />
          </button>
        </div>
      </div>

      <div class="play-setup-body">
        <div v-if="errorMsg" class="mz-alert danger play-alert-row" role="alert">
          <span class="play-alert-text">{{ errorMsg }}</span>
          <button type="button" class="mz-btn mz-btn-ghost mz-btn-icon mz-btn-sm" aria-label="Close" @click="emit('clear-error')">
            <X :size="14" />
          </button>
        </div>
        <div v-if="warningMsg" class="mz-alert warn play-alert-row" role="alert">
          <span class="play-alert-text">{{ warningMsg }}</span>
          <button type="button" class="mz-btn mz-btn-ghost mz-btn-icon mz-btn-sm" aria-label="Close" @click="emit('clear-warning')">
            <X :size="14" />
          </button>
        </div>

        <form class="play-form-stack" @submit.prevent="handleSubmit">
          <!-- Top Host Status & Quick Launch Panel -->
          <div class="play-hero-panel" :class="{ 'play-hero-panel-active': hasActiveSessions }">
            <div class="play-hero-status-row">
              <div class="play-hero-host">
                <span
                  class="play-hero-dot"
                  :class="loadingConfig ? 'dot-loading' : (hasActiveSessions ? 'dot-streaming' : 'dot-idle')"
                ></span>
                <div class="play-hero-host-meta">
                  <div class="play-hero-host-line">
                    <strong class="play-hero-host-name">{{ hostDisplayName }}</strong>
                    <span v-if="hostPlatformLabel" class="mz-pill neutral">{{ hostPlatformLabel }}</span>
                    <span class="mz-pill" :class="hasActiveSessions ? 'info' : 'ok'">
                      {{
                        loadingConfig
                          ? $t('play.host_status_checking')
                          : hasActiveSessions
                            ? $t('play.host_status_streaming', { count: serverConfig.activeSessions })
                            : $t('play.host_status_idle')
                      }}
                    </span>
                  </div>
                  <div v-if="hasActiveSessions" class="play-hero-sessions-list">
                    <span v-for="(s, idx) in activeSessionBadges" :key="idx" class="play-hero-session-chip">
                      {{ s }}
                    </span>
                    <span v-if="serverConfig.runningAppName" class="play-hero-session-chip play-hero-app-chip">
                      {{ serverConfig.runningAppName }}
                    </span>
                  </div>
                </div>
              </div>

              <div class="play-hero-status-actions">
                <button
                  v-if="hasActiveSessions"
                  type="button"
                  class="mz-btn mz-btn-danger mz-btn-sm"
                  :disabled="disconnectingAll || connecting"
                  @click="emit('disconnect-all')"
                  :title="$t('play.disconnect_all_hint')"
                >
                  <Loader2 v-if="disconnectingAll" :size="14" class="play-ui-spin" />
                  <Power v-else :size="14" />
                  <span>{{ disconnectingAll ? $t('play.disconnecting_all') : $t('play.disconnect_all') }}</span>
                </button>
              </div>
            </div>

            <div v-if="hasActiveSessions && activeResolutionLabel" class="play-hero-res-notice">
              <span>{{ $t('play.active_resolution_lock_notice', { res: activeResolutionLabel }) }}</span>
            </div>

            <div class="play-hero-launch-row">
              <div class="mz-field">
                <label for="play-app" class="mz-label">{{ $t('play.app') }}</label>
                <select
                  id="play-app"
                  class="mz-select"
                  :value="effectiveSelectedAppId"
                  @change="onAppSelectChange"
                  :disabled="loadingConfig || connecting || apps.length === 0"
                  required
                >
                  <option v-if="apps.length === 0" :value="0" disabled>
                    {{ loadingConfig ? $t('play.loading_apps') : $t('play.no_apps') }}
                  </option>
                  <option v-else-if="isSelectedAppMissing" :value="effectiveSelectedAppId" disabled>
                    {{ $t('play.missing_app_option') }}
                  </option>
                  <option v-for="app in apps" :key="app.id ?? app.index" :value="app.id ?? app.index">
                    {{ app.name }}
                  </option>
                </select>
              </div>

              <div class="mz-field">
                <label for="play-display-mode" class="mz-label">{{ $t('play.display_mode') }}</label>
                <select id="play-display-mode" class="mz-select" v-model="form.displayMode" :disabled="connecting">
                  <option value="windowed">{{ $t('play.display_windowed') }}</option>
                  <option value="fullscreen">{{ $t('play.display_fullscreen') }}</option>
                </select>
              </div>

              <div class="play-hero-launch-cta">
                <button
                  type="submit"
                  class="mz-btn mz-btn-primary play-launch-btn"
                  :disabled="connecting || disconnectingAll || loadingConfig || apps.length === 0 || isSelectedAppMissing"
                >
                  <Loader2 v-if="connecting" :size="17" class="play-ui-spin" />
                  <Play v-else :size="17" />
                  <span>
                    {{
                      connecting
                        ? $t('play.connecting')
                        : (hasActiveSessions ? $t('play.join_stream') : $t('play.connect'))
                    }}
                  </span>
                </button>
              </div>
            </div>
          </div>

          <!-- Section 0: Scene Presets & Full Backup -->
          <div class="play-presets-bar">
            <div class="play-presets-chips">
              <span class="play-presets-label">{{ $t('play.scene_presets') }}</span>
              <button
                v-for="preset in BUILTIN_SCENE_PRESETS"
                :key="preset.id"
                type="button"
                class="mz-btn mz-btn-sm play-preset-chip"
                :disabled="connecting"
                @click="emit('apply-scene-preset', preset)"
              >
                {{ $t(preset.i18nKey) }}
              </button>
              <span v-for="preset in customScenePresets" :key="preset.id" class="play-preset-group">
                <button
                  type="button"
                  class="mz-btn mz-btn-sm play-preset-chip play-preset-chip-custom"
                  :disabled="connecting"
                  @click="emit('apply-scene-preset', preset)"
                >
                  {{ preset.name }}
                </button>
                <button
                  type="button"
                  class="mz-btn mz-btn-sm play-preset-del"
                  :disabled="connecting"
                  :aria-label="preset.name"
                  @click="emit('delete-scene-preset', preset.id)"
                >
                  ×
                </button>
              </span>
            </div>
            <div class="play-presets-actions">
              <div v-if="savingPreset" class="play-preset-save-inline">
                <input
                  ref="presetNameInputRef"
                  type="text"
                  class="mz-input play-input-sm"
                  maxlength="40"
                  :placeholder="$t('play.preset_save_prompt')"
                  v-model="presetNameDraft"
                  @keydown.enter.prevent="confirmSaveScenePreset"
                  @keydown.esc.prevent="cancelSaveScenePreset"
                />
                <button
                  type="button"
                  class="mz-btn mz-btn-primary mz-btn-sm"
                  :disabled="!presetNameDraft.trim()"
                  @click="confirmSaveScenePreset"
                >
                  {{ $t('play.custom_apply_btn') }}
                </button>
                <button type="button" class="mz-btn mz-btn-sm" @click="cancelSaveScenePreset">×</button>
              </div>
              <button
                v-else
                type="button"
                class="mz-btn mz-btn-sm"
                :disabled="connecting"
                @click="startSaveScenePreset"
              >
                + {{ $t('play.preset_save_current') }}
              </button>
              <button
                type="button"
                class="mz-btn mz-btn-sm"
                :disabled="connecting"
                @click="emit('export-full-backup')"
              >
                {{ $t('play.backup_export') }}
              </button>
              <button
                type="button"
                class="mz-btn mz-btn-sm"
                :disabled="connecting"
                @click="triggerBackupImport"
              >
                {{ $t('play.backup_import') }}
              </button>
              <input
                ref="backupFileInputRef"
                type="file"
                accept=".json,application/json"
                class="play-hidden-input"
                @change="onBackupFileSelected"
              />
            </div>
          </div>

          <!-- Section 1: Video -->
          <div class="play-section-block">
            <div class="play-section-title">{{ $t('play.section_video') }}</div>

            <div class="play-grid" :class="serverConfig.capabilities.hidpiScale ? 'play-grid-video-3' : 'play-grid-video-2'">
              <!-- Resolution -->
              <div class="mz-field">
                <label for="play-resolution" class="mz-label play-label-between">
                  <span>{{ $t('play.resolution') }}</span>
                  <span v-if="hasActiveSessions && activeResolutionLabel" class="mz-pill info play-badge-compact">
                    {{ $t('play.active_resolution_badge', { res: activeResolutionLabel }) }}
                  </span>
                </label>
                <select
                  id="play-resolution"
                  class="mz-select"
                  v-model="form.resolution"
                  :disabled="connecting || (hasActiveSessions && Boolean(activeResolutionLabel))"
                >
                  <option value="window">
                    {{ $t('play.match_window') }} ({{ windowResolution.width }}×{{ windowResolution.height }})
                  </option>
                  <option v-for="preset in RESOLUTION_PRESETS" :key="preset.value" :value="preset.value">
                    {{ preset.label }}
                  </option>
                  <option value="custom">{{ $t('play.resolution_custom') }}</option>
                </select>
                <div v-if="hasActiveSessions && activeResolutionLabel" class="mz-hint play-hint-info">
                  {{ $t('play.active_resolution_field_hint', { res: activeResolutionLabel }) }}
                </div>
              </div>

              <!-- FPS -->
              <div class="mz-field">
                <label for="play-fps" class="mz-label">{{ $t('play.fps') }}</label>
                <select
                  id="play-fps"
                  class="mz-select"
                  :value="customFpsMode ? 'custom' : form.fps"
                  :disabled="connecting"
                  @change="onFpsPresetChange"
                >
                  <option v-for="fpsVal in availableFpsOptions" :key="fpsVal" :value="fpsVal">{{ fpsVal }} FPS</option>
                  <option value="custom">{{ $t('play.fps_custom') }}</option>
                </select>
                <div v-if="customFpsMode" class="play-sub-field">
                  <div class="play-affix-group">
                    <input
                      id="play-custom-fps"
                      ref="customFpsInputRef"
                      type="number"
                      class="mz-input play-input-sm"
                      :min="FPS_MIN"
                      :max="streamLimits.maxFps"
                      step="1"
                      :aria-label="$t('play.custom_fps')"
                      v-model.number="form.fps"
                      :disabled="connecting"
                      @blur="onCustomFpsBlur"
                    />
                    <span class="play-affix-unit">FPS</span>
                  </div>
                  <div class="mz-hint">{{ $t('play.custom_fps_range_hint', { min: FPS_MIN, max: streamLimits.maxFps }) }}</div>
                </div>
              </div>

              <!-- HiDPI Scale -->
              <div v-if="serverConfig.capabilities.hidpiScale" class="mz-field">
                <label for="play-scale" class="mz-label">{{ $t('play.scale') }}</label>
                <select id="play-scale" class="mz-select" v-model.number="form.scale" :disabled="connecting">
                  <option v-for="opt in HIDPI_SCALE_OPTIONS" :key="opt.value" :value="opt.value">
                    {{ opt.preLabel }}
                  </option>
                </select>
                <div v-if="form.scale > 1.0" class="mz-hint">
                  {{ $t('play.logical_preview') }}: {{ logicalPreview.width }}×{{ logicalPreview.height }}
                </div>
              </div>
            </div>

            <!-- Custom Resolution Inputs -->
            <div v-if="form.resolution === 'custom'" class="play-grid play-grid-2">
              <div class="mz-field">
                <label for="play-custom-w" class="mz-label">{{ $t('play.custom_width') }}</label>
                <input
                  id="play-custom-w"
                  type="number"
                  class="mz-input"
                  :min="RESOLUTION_MIN_WIDTH"
                  :max="RESOLUTION_MAX_WIDTH"
                  step="2"
                  v-model.number="form.customWidth"
                  :disabled="connecting"
                />
              </div>
              <div class="mz-field">
                <label for="play-custom-h" class="mz-label">{{ $t('play.custom_height') }}</label>
                <input
                  id="play-custom-h"
                  type="number"
                  class="mz-input"
                  :min="RESOLUTION_MIN_HEIGHT"
                  :max="RESOLUTION_MAX_HEIGHT"
                  step="2"
                  v-model.number="form.customHeight"
                  :disabled="connecting"
                />
              </div>
            </div>

            <div class="play-grid play-grid-bitrate">
              <!-- Bitrate -->
              <div>
                <PlayBitrateControl
                  variant="form"
                  input-id="play-bitrate"
                  :min-mbps="streamLimits.minBitrateMbps"
                  :max-mbps="streamLimits.maxBitrateMbps"
                  :disabled="connecting"
                  v-model="form.bitrateMbps"
                />
              </div>

              <!-- Codec -->
              <div class="mz-field">
                <label for="play-codec" class="mz-label">{{ $t('play.codec') }}</label>
                <select id="play-codec" class="mz-select" v-model="form.codec" :disabled="connecting">
                  <option value="auto">{{ $t('play.codec_auto') }}</option>
                  <option value="hevc" :disabled="!availableCodecs.includes('hevc')">HEVC (H.265)</option>
                  <option value="av1" :disabled="!availableCodecs.includes('av1')">AV1</option>
                  <option value="h264" :disabled="!availableCodecs.includes('h264')">H.264</option>
                </select>
              </div>
            </div>

            <div class="play-grid play-grid-4">
              <!-- Color Space / Gamut -->
              <div class="mz-field">
                <label for="play-color-space" class="mz-label">{{ $t('play.color_space') }}</label>
                <select id="play-color-space" class="mz-select" v-model="form.colorSpace" :disabled="connecting">
                  <option value="bt709">{{ $t('play.color_space_bt709') }}</option>
                  <option value="p3">{{ $t('play.color_space_p3') }}</option>
                  <option value="bt2020">{{ $t('play.color_space_bt2020') }}</option>
                </select>
              </div>

              <!-- Color Depth -->
              <div class="mz-field">
                <label for="play-bit-depth" class="mz-label">{{ $t('play.bit_depth') }}</label>
                <select id="play-bit-depth" class="mz-select" v-model.number="form.bitDepth" :disabled="connecting">
                  <option :value="8">{{ $t('play.bit_depth_8') }}</option>
                  <option :value="10">{{ $t('play.bit_depth_10') }}</option>
                </select>
              </div>

              <!-- Chroma Subsampling -->
              <div class="mz-field">
                <label for="play-chroma" class="mz-label">{{ $t('play.chroma_subsampling') }}</label>
                <select id="play-chroma" class="mz-select" v-model="form.chromaSubsampling" :disabled="connecting">
                  <option value="420">{{ $t('play.chroma_420') }}</option>
                  <option value="444">{{ $t('play.chroma_444') }}</option>
                </select>
              </div>

              <!-- HDR Dynamic Range -->
              <div class="mz-field">
                <label for="play-hdr-mode" class="mz-label">{{ $t('play.hdr_mode') }}</label>
                <select id="play-hdr-mode" class="mz-select" v-model="form.hdrMode" :disabled="connecting">
                  <option value="sdr">{{ $t('play.hdr_sdr') }}</option>
                  <option value="pq">{{ $t('play.hdr_pq') }}</option>
                  <option value="hlg">{{ $t('play.hdr_hlg') }}</option>
                </select>
              </div>
            </div>
            <div
              v-if="form.bitDepth === 10 || form.chromaSubsampling === '444' || form.hdrMode !== 'sdr' || form.colorSpace === 'bt2020'"
              class="mz-hint"
            >
              {{ $t('play.video_profile_browser_fallback_hint') }}
            </div>

            <div class="play-grid play-grid-3">
              <!-- Color Range -->
              <div class="mz-field">
                <label for="play-color-range" class="mz-label">{{ $t('play.color_range') }}</label>
                <select id="play-color-range" class="mz-select" v-model="form.fullRange" :disabled="connecting">
                  <option :value="false">{{ $t('play.color_limited') }}</option>
                  <option :value="true">{{ $t('play.color_full') }}</option>
                </select>
              </div>

              <!-- Packet Size / MTU -->
              <div class="mz-field">
                <label for="play-packetsize" class="mz-label">{{ $t('play.packetsize') }}</label>
                <select id="play-packetsize" class="mz-select" v-model.number="form.packetsize" :disabled="connecting">
                  <option :value="0">{{ $t('play.packetsize_auto') }} ({{ serverConfig.defaultPacketsize }} B)</option>
                  <option :value="1024">1024 B (Conservative VPN)</option>
                  <option :value="1150">1150 B (WireGuard / MTU 1280)</option>
                  <option :value="1200">1200 B (Standard)</option>
                  <option :value="1392">1392 B (LAN)</option>
                </select>
              </div>

              <!-- Jitter Buffer Mode -->
              <div class="mz-field">
                <label for="play-jitter-mode" class="mz-label">{{ $t('play.jitter_mode') }}</label>
                <select id="play-jitter-mode" class="mz-select" v-model="form.jitterMode" :disabled="connecting">
                  <option value="ultra">{{ $t('play.jitter_ultra') }}</option>
                  <option value="balanced">{{ $t('play.jitter_balanced') }}</option>
                  <option value="smooth">{{ $t('play.jitter_smooth') }}</option>
                </select>
              </div>
            </div>

            <div class="play-grid play-grid-4">
              <!-- Video Renderer -->
              <div class="mz-field">
                <label for="play-renderer" class="mz-label">{{ $t('play.renderer_mode') }}</label>
                <select id="play-renderer" class="mz-select" v-model="form.rendererMode" :disabled="connecting">
                  <option value="webgl">{{ $t('play.renderer_webgl') }}</option>
                  <option value="native">{{ $t('play.renderer_native') }}</option>
                </select>
              </div>

              <!-- CAS Sharpening -->
              <div class="mz-field">
                <label for="play-sharpness" class="mz-label">{{ $t('play.sharpness') }}</label>
                <select
                  id="play-sharpness"
                  class="mz-select"
                  v-model.number="form.sharpness"
                  :disabled="connecting || form.rendererMode !== 'webgl'"
                >
                  <option :value="0">{{ $t('play.sharpness_off') }}</option>
                  <option :value="0.35">{{ $t('play.sharpness_light') }}</option>
                  <option :value="0.55">{{ $t('play.sharpness_medium') }}</option>
                  <option :value="0.75">{{ $t('play.sharpness_strong') }}</option>
                  <option v-if="!SHARPNESS_PRESETS.includes(form.sharpness)" :value="form.sharpness">
                    {{ Math.round(form.sharpness * 100) }}%
                  </option>
                </select>
              </div>

              <!-- Scaling Mode -->
              <div class="mz-field">
                <label for="play-scale-mode" class="mz-label">{{ $t('play.scale_mode') }}</label>
                <select id="play-scale-mode" class="mz-select" v-model="form.scaleMode" :disabled="connecting">
                  <option value="fit">{{ $t('play.scale_fit') }}</option>
                  <option value="native">{{ $t('play.scale_native') }}</option>
                </select>
              </div>

              <!-- Video Fit Mode -->
              <div class="mz-field">
                <label for="play-video-fit" class="mz-label">{{ $t('play.video_fit_mode') }}</label>
                <select
                  id="play-video-fit"
                  class="mz-select"
                  v-model="form.videoFitMode"
                  :disabled="connecting || form.scaleMode === 'native'"
                >
                  <option value="contain">{{ $t('play.video_fit_contain') }}</option>
                  <option value="cover">{{ $t('play.video_fit_cover') }}</option>
                  <option value="fill">{{ $t('play.video_fit_fill') }}</option>
                </select>
              </div>
            </div>

            <div class="play-switches-row">
              <label class="play-switch" for="play-dynamic-resize">
                <input id="play-dynamic-resize" class="play-switch-input" type="checkbox" v-model="form.dynamicResize" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.dynamic_resize') }}</span>
              </label>

              <label class="play-switch" for="play-enable-abr">
                <input id="play-enable-abr" class="play-switch-input" type="checkbox" v-model="form.enableAbr" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.enable_abr') }}</span>
              </label>

              <label v-if="serverConfig.capabilities.adaptiveResolution" class="play-switch" for="play-enable-adaptive-res">
                <input
                  id="play-enable-adaptive-res"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.enableAdaptiveResolution"
                  :disabled="connecting"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.enable_adaptive_resolution') }}</span>
              </label>

              <label
                class="play-switch"
                for="play-force-relay"
                :title="serverConfig.hasTurnRelay ? '' : $t('play.force_relay_no_turn')"
              >
                <input
                  id="play-force-relay"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.forceRelay"
                  :disabled="connecting || !serverConfig.hasTurnRelay"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.force_relay') }}</span>
              </label>
            </div>

            <!-- Virtual Display & Screen Mode (capability-gated) -->
            <div v-if="serverConfig.capabilities.virtualDisplay" class="play-grid play-grid-2 play-grid-align-center">
              <div class="mz-field">
                <label for="play-screen-mode" class="mz-label">{{ $t('play.screen_mode') }}</label>
                <select id="play-screen-mode" class="mz-select" v-model.number="form.customScreenMode" :disabled="connecting">
                  <option :value="-1">{{ $t('play.screen_mode_follow_host') }}</option>
                  <option :value="0">{{ $t('play.screen_mode_no_change') }}</option>
                  <option :value="1">{{ $t('play.screen_mode_activate') }}</option>
                  <option :value="2">{{ $t('play.screen_mode_primary') }}</option>
                  <option :value="3">{{ $t('play.screen_mode_only') }}</option>
                  <option :value="4">{{ $t('play.screen_mode_secondary') }}</option>
                </select>
              </div>

              <div class="mz-field">
                <label class="play-switch" for="play-use-vdd">
                  <input id="play-use-vdd" class="play-switch-input" type="checkbox" v-model="form.useVdd" :disabled="connecting" />
                  <span class="play-switch-track" aria-hidden="true"></span>
                  <span class="play-switch-label">{{ $t('play.use_vdd') }}</span>
                </label>
                <div class="mz-hint">{{ $t('play.use_vdd_hint') }}</div>
              </div>
            </div>
          </div>

          <!-- Section 2: Audio Settings -->
          <div class="play-section-block">
            <div class="play-section-title">{{ $t('play.section_audio') }}</div>
            <div class="play-grid play-grid-2">
              <div class="mz-field">
                <label for="play-audio-bitrate" class="mz-label">{{ $t('play.audio_bitrate') }}</label>
                <select id="play-audio-bitrate" class="mz-select" v-model.number="form.audioBitrateKbps" :disabled="connecting">
                  <option :value="32">32 kbps ({{ $t('play.audio_bitrate_voice') }})</option>
                  <option :value="48">48 kbps ({{ $t('play.audio_bitrate_saver') }})</option>
                  <option :value="64">64 kbps ({{ $t('play.audio_bitrate_balanced') }})</option>
                  <option :value="96">96 kbps ({{ $t('play.audio_bitrate_high') }})</option>
                  <option :value="128">128 kbps ({{ $t('play.audio_bitrate_ultra') }})</option>
                  <option :value="192">192 kbps ({{ $t('play.audio_bitrate_max') }})</option>
                </select>
              </div>

              <div class="mz-field">
                <label for="play-audio-ptime" class="mz-label">{{ $t('play.audio_packet_duration') }}</label>
                <select id="play-audio-ptime" class="mz-select" v-model.number="form.audioPacketDurationMs" :disabled="connecting">
                  <option :value="10">10 ms ({{ $t('play.audio_ptime_low_latency') }})</option>
                  <option :value="20">20 ms ({{ $t('play.audio_ptime_balanced') }})</option>
                  <option :value="40">40 ms ({{ $t('play.audio_ptime_low_overhead') }})</option>
                </select>
              </div>
            </div>

            <div class="play-switches-row">
              <label class="play-switch" for="play-audio-vbr">
                <input id="play-audio-vbr" class="play-switch-input" type="checkbox" v-model="form.audioVbr" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.audio_vbr') }}</span>
              </label>

              <label class="play-switch" for="play-audio-silence">
                <input
                  id="play-audio-silence"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.audioSilenceSuppression"
                  :disabled="connecting"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.audio_silence_suppression') }}</span>
              </label>

              <label class="play-switch" for="play-host-audio">
                <input id="play-host-audio" class="play-switch-input" type="checkbox" v-model="form.hostAudio" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.host_audio') }}</span>
              </label>

              <label class="play-switch" for="play-mute-audio">
                <input id="play-mute-audio" class="play-switch-input" type="checkbox" v-model="form.muteAudio" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.mute_audio') }}</span>
              </label>

              <label class="play-switch" for="play-mic">
                <input
                  id="play-mic"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.enableMic"
                  :disabled="connecting || !serverConfig.micEnabled"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.enable_mic') }}</span>
              </label>
            </div>
          </div>

          <!-- Section 3: Input Settings -->
          <div class="play-section-block">
            <div class="play-section-title">{{ $t('play.section_input') }}</div>
            <div class="play-grid" :class="serverConfig.capabilities.localCursor ? 'play-grid-4' : 'play-grid-3'">
              <div class="mz-field">
                <label for="play-mouse-mode" class="mz-label">{{ $t('play.mouse_mode') }}</label>
                <select id="play-mouse-mode" class="mz-select" v-model="form.mouseMode" :disabled="connecting">
                  <option value="desktop">{{ $t('play.mouse_desktop') }}</option>
                  <option value="gaming">{{ $t('play.mouse_gaming') }}</option>
                </select>
              </div>

              <div v-if="serverConfig.capabilities.localCursor" class="mz-field">
                <label for="play-cursor-mode" class="mz-label">{{ $t('play.cursor_mode') }}</label>
                <select
                  id="play-cursor-mode"
                  class="mz-select"
                  v-model="form.cursorMode"
                  :disabled="connecting || form.mouseMode === 'gaming'"
                  :title="localCursorSupported || form.touchMode === 'trackpad' ? '' : $t('play.cursor_local_touch_hint')"
                >
                  <option value="remote">{{ $t('play.cursor_remote') }}</option>
                  <option value="local">
                    {{ localCursorSupported || form.touchMode === 'trackpad' ? $t('play.cursor_local') : $t('play.cursor_local_touch') }}
                  </option>
                </select>
              </div>

              <div class="mz-field">
                <label for="play-shortcuts" class="mz-label">{{ $t('play.capture_shortcuts') }}</label>
                <select id="play-shortcuts" class="mz-select" v-model="form.captureShortcuts" :disabled="connecting">
                  <option value="fullscreen">{{ $t('play.shortcuts_fullscreen') }}</option>
                  <option value="always">{{ $t('play.shortcuts_always') }}</option>
                  <option value="never">{{ $t('play.shortcuts_never') }}</option>
                </select>
              </div>

              <div class="mz-field">
                <label for="play-touch-mode" class="mz-label">{{ $t('play.touch_mode') }}</label>
                <select id="play-touch-mode" class="mz-select" v-model="form.touchMode" :disabled="connecting">
                  <option value="ios">{{ $t('play.touch_ios') }}</option>
                  <option value="direct">{{ $t('play.touch_direct') }}</option>
                  <option value="trackpad">{{ $t('play.touch_trackpad') }}</option>
                </select>
              </div>
            </div>

            <div class="play-switches-row">
              <label v-if="!serverConfig.capabilities.localCursor" class="play-switch" for="play-hide-local-cursor">
                <input
                  id="play-hide-local-cursor"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.hideLocalCursor"
                  :disabled="connecting"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.hide_local_cursor') }}</span>
              </label>

              <label class="play-switch" for="play-swap-ctrl-meta">
                <input id="play-swap-ctrl-meta" class="play-switch-input" type="checkbox" v-model="form.swapCtrlMeta" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.swap_ctrl_meta') }}</span>
              </label>

              <label class="play-switch" for="play-swap-mouse-buttons">
                <input
                  id="play-swap-mouse-buttons"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.swapMouseButtons"
                  :disabled="connecting"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.swap_mouse_buttons') }}</span>
              </label>

              <label class="play-switch" for="play-reverse-scroll">
                <input id="play-reverse-scroll" class="play-switch-input" type="checkbox" v-model="form.reverseScroll" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.reverse_scroll') }}</span>
              </label>

              <label class="play-switch" for="play-enable-gamepad">
                <input id="play-enable-gamepad" class="play-switch-input" type="checkbox" v-model="form.enableGamepad" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.enable_gamepad') }}</span>
              </label>

              <label class="play-switch" for="play-swap-gamepad">
                <input
                  id="play-swap-gamepad"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.swapGamepadButtons"
                  :disabled="connecting || !form.enableGamepad"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.swap_gamepad_buttons') }}</span>
              </label>
            </div>
          </div>

          <!-- Section 4: Host & Overlay -->
          <div class="play-section-block">
            <div class="play-section-title">{{ $t('play.section_host') }}</div>
            <div class="play-grid play-grid-2">
              <div class="mz-field">
                <label for="play-hud-mode" class="mz-label">{{ $t('play.hud_mode') }}</label>
                <div class="play-inline-pair">
                  <select id="play-hud-mode" class="mz-select" v-model="form.hudMode" :disabled="connecting">
                    <option value="expanded">{{ $t('play.hud_expanded') }}</option>
                    <option value="collapsed">{{ $t('play.hud_collapsed') }}</option>
                    <option value="icon">{{ $t('play.hud_icon') }}</option>
                  </select>
                  <button
                    type="button"
                    class="mz-btn"
                    :disabled="connecting"
                    @click="emit('toggle-hud-customizer')"
                    :title="$t('play.hud_customize_title')"
                  >
                    <SlidersHorizontal :size="14" />
                    <span>{{ $t('play.hud_customize_short') }}</span>
                  </button>
                </div>
              </div>

              <div class="mz-field">
                <label for="play-bg-fps-mode" class="mz-label">{{ $t('play.background_fps_mode') }}</label>
                <div class="play-inline-pair">
                  <select id="play-bg-fps-mode" class="mz-select" v-model="form.backgroundFpsMode" :disabled="connecting">
                    <option value="off">{{ $t('play.background_fps_off') }}</option>
                    <option value="hidden">{{ $t('play.background_fps_hidden') }}</option>
                    <option value="blur">{{ $t('play.background_fps_blur') }}</option>
                  </select>
                  <select
                    v-if="form.backgroundFpsMode !== 'off'"
                    id="play-bg-fps-target"
                    class="mz-select play-select-auto"
                    :aria-label="$t('play.background_fps_target')"
                    v-model.number="form.backgroundFps"
                    :disabled="connecting"
                  >
                    <option v-for="fpsVal in BACKGROUND_FPS_OPTIONS" :key="fpsVal" :value="fpsVal">
                      {{ fpsVal }} FPS
                    </option>
                  </select>
                </div>
              </div>
            </div>

            <div class="play-switches-row">
              <label class="play-switch" for="play-clipboard">
                <input
                  id="play-clipboard"
                  class="play-switch-input"
                  type="checkbox"
                  v-model="form.enableClipboard"
                  :disabled="connecting || !serverConfig.clipboardEnabled"
                />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.enable_clipboard') }}</span>
              </label>

              <label class="play-switch" for="play-mute-focus">
                <input id="play-mute-focus" class="play-switch-input" type="checkbox" v-model="form.muteOnFocusLoss" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.mute_on_focus_loss') }}</span>
              </label>

              <label class="play-switch" for="play-keep-awake">
                <input id="play-keep-awake" class="play-switch-input" type="checkbox" v-model="form.keepAwake" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.keep_awake') }}</span>
              </label>

              <label class="play-switch" for="play-auto-reconnect">
                <input id="play-auto-reconnect" class="play-switch-input" type="checkbox" v-model="form.autoReconnect" :disabled="connecting" />
                <span class="play-switch-track" aria-hidden="true"></span>
                <span class="play-switch-label">{{ $t('play.auto_reconnect') }}</span>
              </label>
            </div>
          </div>

          <div class="play-form-footer">
            <button
              type="button"
              class="mz-btn"
              :disabled="connecting || disconnectingAll"
              @click="handleResetDefaults"
              :title="$t('play.reset_defaults')"
            >
              {{ $t('play.reset_defaults') }}
            </button>
            <button
              type="submit"
              class="mz-btn mz-btn-primary play-submit-btn"
              :disabled="connecting || disconnectingAll || loadingConfig || apps.length === 0 || isSelectedAppMissing"
            >
              <Loader2 v-if="connecting" :size="15" class="play-ui-spin" />
              <Play v-else :size="15" />
              <span>{{ connecting ? $t('play.connecting') : (hasActiveSessions ? $t('play.join_stream') : $t('play.connect')) }}</span>
            </button>
          </div>
        </form>
      </div>
    </section>
  </div>
</template>

<script setup>
import { computed, nextTick, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import { FolderUp, Loader2, MonitorPlay, Play, Power, RefreshCw, SlidersHorizontal, X } from 'lucide-vue-next';
import PlayBitrateControl from './PlayBitrateControl.vue';
import {
  BACKGROUND_FPS_OPTIONS,
  BUILTIN_SCENE_PRESETS,
  FPS_MIN,
  FPS_OPTIONS,
  resolveHostStreamLimits,
  HIDPI_SCALE_OPTIONS,
  RESOLUTION_MAX_HEIGHT,
  RESOLUTION_MAX_WIDTH,
  RESOLUTION_MIN_HEIGHT,
  RESOLUTION_MIN_WIDTH,
  RESOLUTION_PRESETS,
  SHARPNESS_PRESETS,
  clampStreamFps,
  selectedAppId,
} from './play_settings.js';

const { t } = useI18n();

const props = defineProps({
  form: { type: Object, required: true },
  serverConfig: { type: Object, required: true },
  apps: { type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array), required: true },
  availableCodecs: { type: /** @type {import('vue').PropType<string[]>} */ (Array), required: true },
  customScenePresets: { type: /** @type {import('vue').PropType<Array<Record<string, any>>>} */ (Array), default: () => [] },
  windowResolution: { type: Object, required: true },
  logicalPreview: { type: Object, required: true },
  localCursorSupported: { type: Boolean, default: true },
  loadingConfig: { type: Boolean, default: false },
  connecting: { type: Boolean, default: false },
  disconnectingAll: { type: Boolean, default: false },
  activeFileUploads: { type: Number, default: 0 },
  errorMsg: { type: String, default: '' },
  warningMsg: { type: String, default: '' },
});

const emit = defineEmits([
  'submit',
  'disconnect-all',
  'reset-defaults',
  'load-config',
  'toggle-file-drawer',
  'toggle-hud-customizer',
  'apply-scene-preset',
  'save-scene-preset',
  'delete-scene-preset',
  'export-full-backup',
  'import-full-backup',
  'clear-error',
  'clear-warning',
]);

const backupFileInputRef = ref(null);
const effectiveSelectedAppId = computed(() => selectedAppId(props.apps, props.form.appid));
const isSelectedAppMissing = computed(
  () => props.apps.length > 0 && !props.apps.some((app) => (app.id ?? app.index) === effectiveSelectedAppId.value)
);
const savingPreset = ref(false);
const presetNameDraft = ref('');
const presetNameInputRef = ref(null);

function startSaveScenePreset() {
  savingPreset.value = true;
  presetNameDraft.value = '';
  nextTick(() => {
    presetNameInputRef.value?.focus();
  });
}

function onAppSelectChange(event) {
  const select = /** @type {HTMLSelectElement | null} */ (event?.target);
  if (select) props.form.appid = Number(select.value);
}

function cancelSaveScenePreset() {
  savingPreset.value = false;
  presetNameDraft.value = '';
}

function confirmSaveScenePreset() {
  const name = presetNameDraft.value.trim();
  if (!name) return;
  emit('save-scene-preset', name);
  cancelSaveScenePreset();
}

function triggerBackupImport() {
  if (backupFileInputRef.value) {
    backupFileInputRef.value.value = '';
    backupFileInputRef.value.click();
  }
}

async function onBackupFileSelected(event) {
  const file = event.target?.files?.[0];
  if (!file) return;
  try {
    const text = await file.text();
    emit('import-full-backup', text);
  } catch (_) {
    emit('import-full-backup', '');
  }
}

const streamLimits = computed(() => resolveHostStreamLimits(props.serverConfig));
const availableFpsOptions = computed(() => FPS_OPTIONS.filter((v) => v <= streamLimits.value.maxFps));
const hasActiveSessions = computed(() => Number(props.serverConfig?.activeSessions || 0) > 0);
const customFpsMode = ref(!availableFpsOptions.value.includes(Number(props.form.fps)));
const customFpsInputRef = ref(null);

watch(
  [() => props.form.fps, availableFpsOptions],
  ([val, options]) => {
    const n = Number(val);
    if (Number.isFinite(n) && n > 0 && !options.includes(n)) {
      customFpsMode.value = true;
    }
  }
);

function onFpsPresetChange(event) {
  const value = event.target.value;
  if (value === 'custom') {
    customFpsMode.value = true;
    props.form.fps = clampStreamFps(props.form.fps, undefined, streamLimits.value.maxFps);
    nextTick(() => {
      customFpsInputRef.value?.focus();
      customFpsInputRef.value?.select();
    });
    return;
  }
  customFpsMode.value = false;
  props.form.fps = clampStreamFps(Number(value), undefined, streamLimits.value.maxFps);
}

function onCustomFpsBlur() {
  props.form.fps = clampStreamFps(props.form.fps, undefined, streamLimits.value.maxFps);
}

function handleSubmit() {
  if (customFpsMode.value) {
    onCustomFpsBlur();
  }
  emit('submit');
}

function handleResetDefaults() {
  customFpsMode.value = false;
  emit('reset-defaults');
}

const hostDisplayName = computed(() => {
  const name = String(props.serverConfig?.hostName || '').trim();
  return name || 'Mizar Host';
});

const hostPlatformLabel = computed(() => {
  const p = String(props.serverConfig?.platform || '').trim().toLowerCase();
  if (p === 'macos' || p === 'darwin') return 'macOS';
  if (p === 'windows' || p === 'win32') return 'Windows';
  if (p === 'linux') return 'Linux';
  return p ? p.toUpperCase() : '';
});

const activeResolutionLabel = computed(() => {
  const res = props.serverConfig?.activeResolution;
  const w = Number(res?.width) || 0;
  const h = Number(res?.height) || 0;
  if (w > 0 && h > 0) {
    return `${w}×${h}`;
  }
  const sessions = Array.isArray(props.serverConfig?.sessions) ? props.serverConfig.sessions : [];
  for (const s of sessions) {
    if (Number(s?.width) > 0 && Number(s?.height) > 0) {
      return `${s.width}×${s.height}`;
    }
  }
  return '';
});

const activeSessionBadges = computed(() => {
  const sessions = Array.isArray(props.serverConfig?.sessions) ? props.serverConfig.sessions : [];
  return sessions.map((s) => {
    const kind = s.transport === 'webrtc' ? 'WebRTC' : 'Moonlight';
    const dim = s.width > 0 && s.height > 0 ? `${s.width}×${s.height}` : '';
    const fps = s.fps > 0 ? `@${s.fps}fps` : '';
    const name = s.clientName ? `${s.clientName} · ` : '';
    return `${name}${kind}${dim ? ` · ${dim}${fps}` : ''}`;
  });
});
</script>

<style scoped>
.play-setup-wrap {
  max-width: 960px;
  margin: 0 auto;
}

.play-setup-card {
  padding: 0;
  overflow: hidden;
}

.play-setup-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 16px 20px;
  border-bottom: 1px solid var(--mz-divider);
}

.play-setup-title-wrap {
  display: flex;
  align-items: center;
  gap: 9px;
}

.play-setup-title-icon {
  color: var(--mz-accent);
  flex-shrink: 0;
}

.play-setup-title {
  margin: 0;
  font-size: 15.5px;
  font-weight: 630;
  letter-spacing: -0.015em;
}

.play-setup-head-actions {
  display: flex;
  align-items: center;
  gap: 8px;
}

.play-setup-body {
  padding: 20px;
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.play-alert-row {
  align-items: center;
  justify-content: space-between;
}

.play-alert-text {
  flex: 1;
  min-width: 0;
}

.play-form-stack {
  display: flex;
  flex-direction: column;
  gap: 20px;
}

.play-hero-panel {
  border-radius: var(--mz-radius-md);
  padding: 16px;
  border: 1px solid var(--mz-border);
  background: var(--mz-surface-subtle);
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.play-hero-panel-active {
  border-color: var(--mz-accent-border);
  box-shadow: 0 0 0 1px var(--mz-accent-soft);
}

.play-hero-status-row {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 10px;
  flex-wrap: wrap;
}

.play-hero-host {
  display: flex;
  align-items: flex-start;
  gap: 10px;
  min-width: 0;
  flex: 1;
}

.play-hero-dot {
  width: 9px;
  height: 9px;
  border-radius: 50%;
  margin-top: 6px;
  flex-shrink: 0;
}

.play-hero-dot.dot-idle {
  background: var(--mz-ok);
  box-shadow: 0 0 0 3px var(--mz-ok-soft);
}

.play-hero-dot.dot-streaming {
  background: var(--mz-accent);
  box-shadow: 0 0 0 3px var(--mz-accent-soft);
}

.play-hero-dot.dot-loading {
  background: var(--mz-warn);
  box-shadow: 0 0 0 3px var(--mz-warn-soft);
}

.play-hero-host-meta {
  display: flex;
  flex-direction: column;
  gap: 6px;
  min-width: 0;
}

.play-hero-host-line {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 7px;
}

.play-hero-host-name {
  font-size: 14.5px;
  font-weight: 640;
  color: var(--mz-text);
  line-height: 1.3;
}

.play-hero-sessions-list {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.play-hero-session-chip {
  font-size: 11.75px;
  padding: 2px 8px;
  border-radius: 7px;
  background: var(--mz-surface);
  border: 1px solid var(--mz-border);
  color: var(--mz-text-secondary);
  font-variant-numeric: tabular-nums;
}

.play-hero-app-chip {
  font-weight: 600;
  color: var(--mz-text);
}

.play-hero-status-actions {
  display: flex;
  align-items: center;
  gap: 8px;
  flex-shrink: 0;
}

.play-hero-res-notice {
  font-size: 12.5px;
  padding: 8px 11px;
  border-radius: var(--mz-radius-sm);
  background: var(--mz-accent-soft);
  border: 1px solid var(--mz-accent-border);
  color: var(--mz-text);
}

.play-hero-launch-row {
  display: grid;
  grid-template-columns: minmax(0, 1.35fr) minmax(0, 0.85fr) minmax(170px, 0.95fr);
  gap: 12px;
  align-items: end;
}

.play-launch-btn {
  width: 100%;
  min-height: 38px;
  font-size: 14px;
  font-weight: 620;
}

.play-presets-bar {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding: 10px 12px;
  border-radius: var(--mz-radius-md);
  border: 1px solid var(--mz-border);
  background: var(--mz-surface-subtle);
}

.play-presets-chips,
.play-presets-actions {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 6px;
}

.play-presets-label {
  font-size: 12px;
  font-weight: 600;
  color: var(--mz-text-muted);
  margin-right: 2px;
}

.play-preset-group {
  display: inline-flex;
  align-items: stretch;
}

.play-preset-chip {
  padding: 4px 9px;
  font-size: 12px;
}

.play-preset-chip-custom {
  border-color: var(--mz-accent-border);
  color: var(--mz-accent);
  border-top-right-radius: 0;
  border-bottom-right-radius: 0;
}

.play-preset-del {
  padding: 4px 7px;
  font-size: 12px;
  border-color: var(--mz-accent-border);
  color: var(--mz-accent);
  border-left: 0;
  border-top-left-radius: 0;
  border-bottom-left-radius: 0;
}

.play-preset-save-inline {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  width: 230px;
}

.play-input-sm {
  padding: 5px 8px;
  font-size: 12.5px;
}

.play-hidden-input {
  display: none;
}

.play-section-block {
  display: flex;
  flex-direction: column;
  gap: 14px;
}

.play-section-title {
  font-size: 11.75px;
  font-weight: 680;
  text-transform: uppercase;
  letter-spacing: 0.06em;
  color: var(--mz-text-muted);
  border-bottom: 1px solid var(--mz-divider);
  padding-bottom: 6px;
}

.play-grid {
  display: grid;
  gap: 14px;
}

.play-grid-2 {
  grid-template-columns: repeat(2, minmax(0, 1fr));
}

.play-grid-3 {
  grid-template-columns: repeat(3, minmax(0, 1fr));
}

.play-grid-4 {
  grid-template-columns: repeat(4, minmax(0, 1fr));
}

.play-grid-video-3 {
  grid-template-columns: minmax(0, 5fr) minmax(0, 3fr) minmax(0, 4fr);
}

.play-grid-video-2 {
  grid-template-columns: minmax(0, 2fr) minmax(0, 1fr);
}

.play-grid-bitrate {
  grid-template-columns: minmax(0, 2fr) minmax(0, 1fr);
  align-items: end;
}

.play-grid-align-center {
  align-items: center;
}

.play-label-between {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.play-badge-compact {
  padding: 1px 7px;
  font-size: 11px;
}

.play-hint-info {
  color: var(--mz-info);
}

.play-sub-field {
  margin-top: 6px;
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.play-affix-group {
  display: flex;
  align-items: stretch;
}

.play-affix-group .mz-input {
  border-top-right-radius: 0;
  border-bottom-right-radius: 0;
}

.play-affix-unit {
  display: inline-flex;
  align-items: center;
  padding: 0 9px;
  font-size: 12px;
  font-weight: 560;
  color: var(--mz-text-muted);
  background: var(--mz-surface-subtle);
  border: 1px solid var(--mz-border-strong);
  border-left: 0;
  border-top-right-radius: var(--mz-radius-sm);
  border-bottom-right-radius: var(--mz-radius-sm);
  white-space: nowrap;
}

.play-inline-pair {
  display: flex;
  align-items: center;
  gap: 8px;
}

.play-inline-pair > :first-child {
  flex: 1;
  min-width: 0;
}

.play-select-auto {
  width: auto;
  flex-shrink: 0;
}

.play-switches-row {
  display: flex;
  flex-wrap: wrap;
  gap: 10px 20px;
  padding-top: 2px;
}

.play-switch {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  cursor: pointer;
  user-select: none;
  font-size: 13px;
  color: var(--mz-text-secondary);
}

.play-switch-input {
  position: absolute;
  opacity: 0;
  width: 0;
  height: 0;
  pointer-events: none;
}

.play-switch-track {
  position: relative;
  width: 34px;
  height: 20px;
  border-radius: 999px;
  background: var(--mz-border-strong);
  flex-shrink: 0;
  transition: background-color 150ms var(--mz-ease);
}

.play-switch-track::after {
  content: '';
  position: absolute;
  top: 2px;
  left: 2px;
  width: 16px;
  height: 16px;
  border-radius: 50%;
  background: #ffffff;
  box-shadow: 0 1px 2px rgba(15, 23, 42, 0.25);
  transition: transform 150ms var(--mz-ease);
}

.play-switch-input:checked + .play-switch-track {
  background: var(--mz-accent);
}

.play-switch-input:checked + .play-switch-track::after {
  transform: translateX(14px);
}

.play-switch-input:focus-visible + .play-switch-track {
  outline: 2px solid var(--mz-accent);
  outline-offset: 2px;
}

.play-switch-input:disabled + .play-switch-track,
.play-switch-input:disabled ~ .play-switch-label {
  opacity: 0.48;
  cursor: not-allowed;
}

.play-switch-label {
  line-height: 1.3;
}

.play-form-footer {
  display: flex;
  flex-wrap: wrap;
  justify-content: flex-end;
  gap: 10px;
  padding-top: 12px;
  border-top: 1px solid var(--mz-divider);
}

.play-submit-btn {
  padding-left: 20px;
  padding-right: 20px;
}

@media (max-width: 860px) {
  .play-setup-head,
  .play-setup-body {
    padding: 14px;
  }

  .play-hero-launch-row,
  .play-grid-video-3,
  .play-grid-video-2,
  .play-grid-bitrate,
  .play-grid-3,
  .play-grid-2 {
    grid-template-columns: 1fr;
  }

  .play-grid-4 {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
}
</style>
