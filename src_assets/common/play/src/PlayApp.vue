<template>
  <div ref="playRootRef" class="play-root" :style="playThemeVars">
    <!-- Pre-connect configuration view -->
    <template v-if="!isStreaming">
      <slot name="navbar" />
      <PlayConnectForm
        :form="form"
        :server-config="serverConfig"
        :apps="apps"
        :available-codecs="availableCodecs"
        :custom-scene-presets="customScenePresets"
        :window-resolution="windowResolution"
        :logical-preview="logicalPreview"
        :local-cursor-supported="localCursorSupported"
        :loading-config="loadingConfig"
        :connecting="connecting"
        :disconnecting-all="disconnectingAll"
        :active-file-uploads="activeFileUploads"
        :error-msg="errorMsg"
        :warning-msg="warningMsg"
        @submit="startStream"
        @disconnect-all="disconnectAllSessions"
        @reset-defaults="resetDefaults"
        @load-config="loadConfig"
        @toggle-file-drawer="toggleFileDrawer"
        @toggle-hud-customizer="toggleHudCustomizer"
        @apply-scene-preset="applyScenePreset"
        @save-scene-preset="saveScenePreset"
        @delete-scene-preset="removeScenePreset"
        @export-full-backup="exportFullBackup"
        @import-full-backup="importFullBackup"
        @clear-error="errorMsg = ''"
        @clear-warning="warningMsg = ''"
      />
    </template>

    <!-- Full-viewport streaming stage -->
    <div
      v-show="isStreaming"
      ref="stageRef"
      class="play-stage"
      :class="{
        'play-stage-portrait-split': isPortraitSplitActive,
        'play-hide-cursor':
          !customButtonsEditing &&
          (serverConfig.capabilities.localCursor
            ? effectiveCursorMode === 'remote'
            : form.hideLocalCursor || isPointerLocked),
        'play-local-cursor':
          !customButtonsEditing &&
          serverConfig.capabilities.localCursor &&
          effectiveCursorMode === 'local',
      }"
      :style="stageCursorStyle"
      tabindex="0"
      @dragenter.prevent="onStageDragEnter"
      @dragover.prevent="onStageDragOver"
      @dragleave.prevent="onStageDragLeave"
      @drop.prevent="onStageDrop"
    >
      <div
        ref="viewportRef"
        class="play-viewport"
        :class="{
          'play-viewport-safari': isSafariBrowser,
          'play-viewport-smooth': !isPinchingViewport && (isViewportTransformActive || isViewportResetting),
          'play-viewport-active': isViewportTransformActive,
        }"
        :style="viewportStyle"
        @transitionend="handleViewportTransitionEnd"
      >
        <video
          ref="videoRef"
          class="play-video"
          :style="videoStyle"
          autoplay
          playsinline
          webkit-playsinline
          disablepictureinpicture
          disableremoteplayback
        ></video>
        <canvas
          v-if="shouldUseWebGlCanvas"
          ref="canvasRef"
          class="play-canvas"
        ></canvas>
      </div>

      <!-- Invisible off-screen input proxy for 3-finger native soft keyboard summon -->
      <input
        ref="softKeyboardRef"
        type="text"
        class="play-soft-kb-proxy"
        autocomplete="off"
        autocorrect="off"
        autocapitalize="off"
        spellcheck="false"
        inputmode="text"
        aria-hidden="true"
        tabindex="-1"
        @focus="onSoftKbFocus"
        @blur="onSoftKbBlur"
        @compositionstart="onSoftKbCompositionStart"
        @compositionend="onSoftKbCompositionEnd"
        @input="onSoftKbInput"
        @keydown="onSoftKbKeyDown"
      />
    </div>

    <!-- Single top-level overlay stacking root above hardware <video> (.play-viewport z-index: 0) -->
    <div class="play-overlay-root" :class="{ 'play-overlay-root-safari': isSafariBrowser }">
      <!-- Client-rendered local cursor overlay for touch/iOS trackpad mode -->
      <div
        v-if="showVirtualTouchCursor"
        class="play-virtual-cursor"
        :style="virtualCursorStyle"
        aria-hidden="true"
      >
        <img
          v-if="localCursorShape?.dataUrl"
          :src="localCursorShape.dataUrl"
          :width="localCursorShape.width"
          :height="localCursorShape.height"
          class="play-virtual-cursor-img"
          alt=""
          draggable="false"
        />
        <svg
          v-else
          class="play-virtual-cursor-fallback"
          width="20"
          height="24"
          viewBox="0 0 20 24"
          fill="none"
          xmlns="http://www.w3.org/2000/svg"
        >
          <path
            d="M2 2L2 19.5L6.6 15.1L10.1 22L12.9 20.6L9.4 13.8L16.2 13.8L2 2Z"
            fill="#111111"
            stroke="#FFFFFF"
            stroke-width="1.6"
            stroke-linejoin="round"
          />
        </svg>
      </div>

      <!-- Subtle fingertip feedback ripples for iOS native touch mode -->
      <div v-if="isStreaming && touchRipples.length > 0" class="play-touch-ripples" aria-hidden="true">
        <span
          v-for="r in touchRipples"
          :key="r.id"
          class="play-touch-ripple"
          :class="`play-touch-ripple-${r.kind}`"
          :style="{ left: `${r.x}px`, top: `${r.y}px` }"
        ></span>
      </div>

      <!-- Collapsible & freely movable top HUD pill + Performance Overlay -->
      <PlayHudBar
        v-if="isStreaming"
        ref="hudBarRef"
        :hud-state="hudState"
        :hud-config="hudConfig"
        :hud-pos="hudPos"
        :hud-keys-open="hudKeysOpen"
        :hud-toast="hudToast"
        :connection-state="connectionState"
        :connection-lost="connectionLost"
        :negotiated="negotiated"
        :negotiated-summary="negotiatedSummary"
        :stats="stats"
        :adaptive-res-state="adaptiveResState"
        v-model:live-bitrate-mbps="liveBitrateMbps"
        :abr-pulse="abrPulse"
        :viewport-scale="viewport.scale"
        :soft-keyboard-open="softKeyboardOpen"
        :is-fullscreen="isFullscreen"
        :is-pointer-locked="isPointerLocked"
        :form="form"
        :server-config="serverConfig"
        :file-drawer-open="fileDrawerOpen"
        :active-file-uploads="activeFileUploads"
        :is-exact-one-to-one="isExactOneToOne"
        :webgl-active="webglActive"
        :custom-buttons-enabled="customButtonsState.enabled"
        :custom-buttons-editing="customButtonsEditing"
        :custom-buttons-state="customButtonsState"
        :open-custom-dock-ids="openCustomDockIds"
        :has-active-mic="hasActiveMic"
        :mic-muted="micMuted"
        :show-perf-overlay="showPerfOverlay"
        :drawer-open="drawerOpen"
        :hud-customizer-open="hudCustomizerOpen"
        :sticky-mods="stickyMods"
        :window-size="windowSize"
        :window-resolution="windowResolution"
        :is-coarse-pointer="isCoarsePointer"
        @set-hud-state="setHudState"
        @reset-hud-position="resetHudPosition"
        @save-hud-position="onSaveHudPosition"
        @open-hud-customizer="openHudCustomizer"
        @reset-viewport-zoom="resetViewportZoom"
        @toggle-soft-keyboard="toggleSoftKeyboard()"
        @toggle-fullscreen="toggleFullscreen"
        @toggle-pointer-lock="togglePointerLock"
        @sync-clipboard="syncClipboardToHost(true)"
        @toggle-file-drawer="toggleFileDrawer"
        @toggle-scale-mode="toggleScaleMode"
        @toggle-renderer="toggleRenderer"
        @toggle-audio-mute="toggleAudioMute"
        @toggle-mic-mute="toggleMicMute"
        @volume-change="onVolumeChange"
        @commit-live-bitrate="commitLiveBitrate"
        @toggle-live-abr="toggleLiveAbr"
        @toggle-live-adaptive-resolution="toggleLiveAdaptiveResolution"
        @apply-live-resolution="applyLiveResolution"
        @fit-window-now="fitWindowNow"
        @toggle-touch-mode="toggleTouchMode"
        @select-touch-mode="selectTouchMode"
        @toggle-hud-keys="hudKeysOpen = !hudKeysOpen"
        @toggle-custom-buttons="toggleCustomButtons"
        @toggle-custom-buttons-edit="toggleCustomButtonsEdit"
        @select-custom-profile="selectCustomProfile"
        @toggle-perf-overlay="showPerfOverlay = !showPerfOverlay"
        @request-idr="requestIdr"
        @disconnect="disconnectStream"
        @toggle-drawer="toggleDrawer"
        @hold-mouse="holdMouse"
        @toggle-sticky-mod="toggleStickyMod"
        @tap-key="tapKey"
        @hud-edge-hidden-change="hudEdgeHidden = $event"
      />

      <!-- Moonlight V+ Style In-Stream Quick Settings Drawer -->
      <PlayQuickSettingsDrawer
        ref="quickDrawerRef"
        :open="drawerOpen"
        :streaming="isStreaming"
        :form="form"
        :server-config="serverConfig"
        :hud-config="hudConfig"
        :hud-state="hudState"
        :has-custom-hud-pos="hudPos.custom"
        :custom-buttons-state="customButtonsState"
        :custom-buttons-editing="customButtonsEditing"
        :is-mac-host="isMacHost"
        v-model:live-bitrate-mbps="liveBitrateMbps"
        :live-scale="liveScale"
        :live-logical-preview="liveLogicalPreview"
        :negotiated="negotiated"
        :current-resolution="currentStreamResolution"
        :window-resolution="windowResolution"
        :scale-updating="scaleUpdating"
        :has-active-mic="hasActiveMic"
        :mic-muted="micMuted"
        :active-display-index="activeDisplayIndex"
        :displays-refreshing="displaysRefreshing"
        :effective-cursor-mode="effectiveCursorMode"
        :local-cursor-supported="localCursorSupported"
        :host-cursor-enabled="hostCursorEnabled"
        :webgl-active="webglActive"
        :show-perf-overlay="showPerfOverlay"
        :viewport-scale="viewport.scale"
        :disconnecting-all="disconnectingAll"
        @close="closeDrawer"
        @toggle-audio-mute="toggleAudioMute"
        @toggle-mic-mute="toggleMicMute"
        @volume-change="onVolumeChange"
        @commit-live-bitrate="commitLiveBitrate"
        @toggle-live-abr="toggleLiveAbr"
        @toggle-live-adaptive-resolution="toggleLiveAdaptiveResolution"
        @apply-live-resolution="applyLiveResolution"
        @fit-window-now="fitWindowNow"
        @toggle-scale-mode="toggleScaleMode"
        @toggle-renderer="toggleRenderer"
        @toggle-perf-overlay="showPerfOverlay = !showPerfOverlay"
        @request-idr="requestIdr"
        @sharpness-change="onSharpnessChange"
        @select-live-scale="selectLiveScale"
        @apply-video-profile="applyVideoProfileInStream"
        @switch-host-display="switchHostDisplay"
        @refresh-host-displays="refreshHostDisplays"
        @select-cursor-mode="selectCursorMode"
        @toggle-host-cursor="toggleHostCursor"
        @reset-viewport-zoom="resetViewportZoom"
        @toggle-custom-buttons="toggleCustomButtons"
        @open-custom-buttons-edit="openCustomButtonsEditFromDrawer"
        @select-custom-profile="selectCustomProfile"
        @open-custom-profile-manager="openCustomProfileManagerFromDrawer"
        @open-custom-transfer="openCustomTransferFromDrawer"
        @reset-hud-position="resetHudPosition"
        @reset-hud-defaults="resetHudConfig"
        @set-hud-state="setHudState"
        @send-host-combo="sendMacCombo"
        @start-host-switcher="startHostSwitcher"
        @send-host-action="sendHostAction"
        @tap-key="tapKey"
        @disconnect="disconnectStream"
        @disconnect-all="disconnectAllSessions"
      />

      <!-- Custom On-Screen Buttons Overlay & Layout Editor -->
      <CustomButtonsOverlay
        v-if="isStreaming"
        ref="customOverlayRef"
        :session="activeSession"
        :state="customButtonsState"
        :open-dock-ids="openCustomDockIds"
        v-model:editing="customButtonsEditing"
        :visible="customButtonsState.enabled || customButtonsEditing"
        :is-streaming="isStreaming"
        :soft-keyboard-open="softKeyboardOpen"
        :keyboard-lift-y="keyboardLiftY"
        :host-platform="serverConfig.platform"
        :viewport-size="windowSize"
        @client-action="handleCustomClientAction"
        @update-kb-anchor="handleCustomKbAnchorUpdate"
        @toast="showHudToast"
      />

      <!-- Reconnect & Drag-and-Drop Overlays -->
      <PlayStatusOverlays
        v-if="isStreaming"
        ref="statusOverlaysRef"
        :connection-lost="connectionLost"
        :reconnecting="reconnecting"
        :reconnect-state="reconnectState"
        :stage-drag-active="stageDragActive"
        :file-default-dir-label="fileDefaultDirLabel"
        :clipboard-file-offer="clipboardFileOffer"
        :clipboard-file-offer-countdown="clipboardFileOfferCountdown"
        @reconnect="reconnectStream"
        @disconnect="disconnectStream"
        @download-file-offer="downloadClipboardFileOffer"
        @dismiss-file-offer="dismissClipboardFileOffer"
        @mute-file-offers="muteClipboardFileOffers"
      />

      <!-- Shared File Transfer Drawer (available before and during streaming) -->
      <FileTransferDrawer
        ref="fileDrawerRef"
        :open="fileDrawerOpen"
        :can-configure-upload-dir="serverConfig.capabilities.canConfigureUploadDir"
        :streaming="isStreaming"
        @close="closeFileDrawer"
        @toast="showHudToast"
        @queue-change="activeFileUploads = $event"
        @default-dir-change="fileDefaultDirLabel = $event"
      />

      <!-- Shared HUD Toolbar Customizer Drawer (available before and during streaming) -->
      <HudCustomizerDrawer
        ref="hudCustomizerRef"
        :open="hudCustomizerOpen"
        :streaming="isStreaming"
        :config="hudConfig"
        :hud-state="hudState"
        :has-custom-pos="hudPos.custom"
        :is-mac-host="isMacHost"
        @close="closeHudCustomizer"
        @set-hud-state="setHudState"
        @reset-position="resetHudPosition"
        @reset-defaults="resetHudConfig"
      />

      <!-- Pre-connect shared toast (in-stream toasts render anchored to the movable HUD) -->
      <div v-if="!isStreaming && hudToast" class="play-global-toast" role="status" aria-live="polite">
        {{ hudToast }}
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import './play_ui.css';
import CustomButtonsOverlay from './CustomButtonsOverlay.vue';
import FileTransferDrawer from './FileTransferDrawer.vue';
import HudCustomizerDrawer from './HudCustomizerDrawer.vue';
import PlayConnectForm from './PlayConnectForm.vue';
import PlayHudBar from './PlayHudBar.vue';
import PlayQuickSettingsDrawer from './PlayQuickSettingsDrawer.vue';
import PlayStatusOverlays from './PlayStatusOverlays.vue';
import {
  CUSTOM_BUTTONS_STORAGE_KEY,
  getRecommendedProfileId,
  isBuiltinProfileMismatchedForHost,
  isMacHostPlatform,
  loadCustomButtonsState,
  saveCustomButtonsState,
} from './custom_buttons.js';
import {
  applyHudPreset,
  buildPlayThemeVars,
  hasAnyVisibleStat,
  loadHudConfig,
  saveHudConfig,
} from './hud_config.js';
import { PlayClipboardController, isEditableElement } from './play_clipboard.js';
import {
  STICKY_MOD_VKS,
  applyScenePresetToForm,
  clampFormToHostLimits,
  createDefaultPlayForm,
  createScenePresetFromForm,
  deleteCustomScenePreset,
  exportFullPlayBackup,
  getViewportOrientation,
  loadCustomScenePresets,
  loadHudPosition,
  loadPlaySettings,
  selectedAppId,
  parseFullPlayBackup,
  saveCustomScenePresets,
  saveHudPosition,
  savePlaySettings,
} from './play_settings.js';
import { useHostDisplays } from './use_host_displays.js';
import { useStageViewport } from './use_stage_viewport.js';
import { createStreamState, useStreamSession } from './use_stream_session.js';
import {
  buildClipboardFileDownloadUrl,
  fetchWebRtcConfig,
  normalizeHostDisplays,
  normalizeServerCapabilities,
} from './webrtc_session.js';

const emit = defineEmits(['streaming-change']);
const { t } = useI18n();
const isCoarsePointer = typeof window !== 'undefined' && Boolean(window.matchMedia?.('(pointer: coarse)').matches);
const isSafariBrowser =
  typeof navigator !== 'undefined' &&
  /Safari/i.test(navigator.userAgent || '') &&
  !/Chrome|Chromium|CriOS|Edg|OPR|Firefox|FxiOS/i.test(navigator.userAgent || '');

const serverConfig = reactive({
  hostName: '',
  platform: '',
  apps: [],
  codecs: ['hevc', 'h264'],
  displays: [],
  hostCursor: true,
  activeSessions: 0,
  runningAppId: 0,
  runningAppName: '',
  sessions: [],
  activeResolution: null,
  micEnabled: false,
  clipboardEnabled: false,
  clipboardBlobSupported: false,
  clipboardAck: false,
  defaultPacketsize: 1200,
  iceServers: [],
  hasTurnRelay: false,
  capabilities: normalizeServerCapabilities(),
});

const isMacHost = computed(() => !serverConfig.platform || isMacHostPlatform(serverConfig.platform));
const apps = computed(() => serverConfig.apps || []);
const availableCodecs = computed(() => serverConfig.codecs || ['h264']);

const form = reactive(loadPlaySettings({ isCoarsePointer }));

const loadingConfig = ref(true);
const errorMsg = ref('');
const warningMsg = ref('');
const hudToast = ref('');
let toastTimer = null;
let isUnmounted = false;

const streamState = createStreamState();
const { isStreaming, connectionLost, multiSessionResizeLocked, negotiated, stats } = streamState;

watch(
  isStreaming,
  (active) => {
    emit('streaming-change', Boolean(active));
  },
  { immediate: true }
);

const hudState = ref('expanded');
const hudEdgeHidden = ref(false);
const hudConfig = reactive(loadHudConfig(undefined, { isTouch: isCoarsePointer }));
const hudPos = reactive({
  custom: false,
  x: 0,
  y: 10,
  rx: undefined,
  ry: undefined,
  dock: 'none',
  orientations: null,
});
const playThemeVars = computed(() => buildPlayThemeVars(hudConfig));

const activeDrawer = ref(null); // null | 'settings' | 'files' | 'hud'
const drawerOpen = computed(() => activeDrawer.value === 'settings');
const fileDrawerOpen = computed(() => activeDrawer.value === 'files');
const hudCustomizerOpen = computed(() => activeDrawer.value === 'hud');
const activeFileUploads = ref(0);
const fileDefaultDirLabel = ref('');
const stageDragActive = ref(false);
let stageDragDepth = 0;
const showPerfOverlay = ref(false);
const hudKeysOpen = ref(false);
const stickyMods = reactive({ cmd: false, ctrl: false, alt: false, shift: false });

const playRootRef = ref(null);
const stageRef = ref(null);
const viewportRef = ref(null);
const videoRef = ref(null);
const canvasRef = ref(null);
const hudBarRef = ref(null);
const quickDrawerRef = ref(null);
const fileDrawerRef = ref(null);
const hudCustomizerRef = ref(null);
const customOverlayRef = ref(null);
const statusOverlaysRef = ref(null);
const softKeyboardRef = ref(null);

const hadSavedCustomButtons = (() => {
  try {
    return Boolean(typeof localStorage !== 'undefined' && localStorage.getItem(CUSTOM_BUTTONS_STORAGE_KEY));
  } catch {
    return false;
  }
})();
const customButtonsState = reactive(loadCustomButtonsState({ isTouch: isCoarsePointer }));
const openCustomDockIds = reactive(new Set());
const customButtonsEditing = ref(false);
const customScenePresets = ref(loadCustomScenePresets());

const isStatsUiVisible = computed(
  () =>
    isStreaming.value &&
    (showPerfOverlay.value || (!hudEdgeHidden.value && hudState.value !== 'icon' && hasAnyVisibleStat(hudConfig)))
);

function showHudToast(text) {
  hudToast.value = text;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    hudToast.value = '';
  }, 2200);
}

function clearHudToast() {
  clearTimeout(toastTimer);
  toastTimer = null;
  hudToast.value = '';
}

function clampHudPosition() {
  hudBarRef.value?.clampPosition?.();
}

function isHudElement(el) {
  if (!(el instanceof Node)) return false;
  return Boolean(
    hudBarRef.value?.containsNode?.(el) ||
      quickDrawerRef.value?.containsNode?.(el) ||
      fileDrawerRef.value?.containsNode?.(el) ||
      hudCustomizerRef.value?.containsNode?.(el) ||
      customOverlayRef.value?.containsNode?.(el) ||
      statusOverlaysRef.value?.containsNode?.(el)
  );
}

function resetStickyMods() {
  stickyMods.cmd = false;
  stickyMods.ctrl = false;
  stickyMods.alt = false;
  stickyMods.shift = false;
}

function getStickyModMask() {
  let mask = 0;
  if (stickyMods.shift) mask |= 0x01;
  if (stickyMods.ctrl) mask |= 0x02;
  if (stickyMods.alt) mask |= 0x04;
  if (stickyMods.cmd) mask |= 0x08;
  return mask;
}

// Clipboard file offer card state
const clipboardFileOffer = ref(null);
const clipboardFileOfferCountdown = ref(10);
const clipboardFileOffersMuted = ref(false);
let clipboardFileOfferTimer = null;
const fileOfferDownloadTimers = new Set();

function clearFileOfferDownloadTimers() {
  for (const timer of fileOfferDownloadTimers) {
    clearTimeout(timer);
  }
  fileOfferDownloadTimers.clear();
}

function dismissClipboardFileOffer() {
  if (clipboardFileOfferTimer) {
    clearInterval(clipboardFileOfferTimer);
    clipboardFileOfferTimer = null;
  }
  clipboardFileOffer.value = null;
}

function muteClipboardFileOffers() {
  clipboardFileOffersMuted.value = true;
  dismissClipboardFileOffer();
  showHudToast(t('play.cb_file_offer_muted_toast'));
}

function handleIncomingClipboardFileOffer(offer) {
  if (!isStreaming.value || !form.enableClipboard || clipboardFileOffersMuted.value || !offer) {
    return;
  }
  dismissClipboardFileOffer();
  clipboardFileOffer.value = offer;
  clipboardFileOfferCountdown.value = 10;
  clipboardFileOfferTimer = setInterval(() => {
    clipboardFileOfferCountdown.value -= 1;
    if (clipboardFileOfferCountdown.value <= 0) {
      dismissClipboardFileOffer();
    }
  }, 1000);
}

function downloadClipboardFileOffer() {
  const offer = clipboardFileOffer.value;
  dismissClipboardFileOffer();
  if (!offer || !Array.isArray(offer.downloadableFiles) || offer.downloadableFiles.length === 0) {
    return;
  }
  const files = offer.downloadableFiles;
  showHudToast(t('play.cb_file_offer_downloading', { count: files.length }));
  files.forEach((file, idx) => {
    const trigger = () => {
      if (isUnmounted) return;
      const a = document.createElement('a');
      a.href = buildClipboardFileDownloadUrl(offer.id, file.index, offer.legacy);
      a.download = file.name || `file-${file.index}`;
      a.rel = 'noopener';
      a.style.display = 'none';
      document.body.appendChild(a);
      a.click();
      document.body.removeChild(a);
    };
    if (idx === 0) {
      trigger();
    } else {
      const timer = setTimeout(() => {
        fileOfferDownloadTimers.delete(timer);
        trigger();
      }, idx * 180);
      fileOfferDownloadTimers.add(timer);
    }
  });
}

let streamCtx = null;

const clipboardController = new PlayClipboardController({
  isStreaming: () => isStreaming.value,
  isEnabled: () => Boolean(form.enableClipboard && serverConfig.clipboardEnabled),
  isCustomButtonsEditing: () => customButtonsEditing.value,
  getSession: () => streamCtx?.getSession() || null,
  getInputHandler: () => streamCtx?.getInputHandler() || null,
  getHostPlatform: () => serverConfig.platform || 'macos',
  onToast: showHudToast,
});

const displaysCtx = useHostDisplays({
  serverConfig,
  isStreaming,
  getSession: () => streamCtx?.getSession() || null,
  showHudToast,
  isUnmounted: () => isUnmounted,
});

const viewportCtx = useStageViewport({
  form,
  negotiated,
  stats,
  isStreaming,
  connectionLost,
  multiSessionResizeLocked,
  getSession: () => streamCtx?.getSession() || null,
  getInputHandler: () => streamCtx?.getInputHandler() || null,
  stageRef,
  viewportRef,
  softKeyboardRef,
  isHudElement,
  clipboardController,
  clampHudPosition,
  showHudToast,
  isUnmounted: () => isUnmounted,
});

function restoreStageFocusAfterDrawerClose() {
  if (!isStreaming.value) return;
  if (document.activeElement instanceof HTMLElement && isEditableElement(document.activeElement)) {
    document.activeElement.blur();
  }
  stageRef.value?.focus({ preventScroll: true });
}

function setActiveDrawer(next, { restoreFocus = true } = {}) {
  if (activeDrawer.value === next) return;
  activeDrawer.value = next;
  streamCtx?.releaseAllSessionInputs();
  if (next === 'settings' && isStreaming.value) {
    displaysCtx.refreshHostDisplays();
  }
  if (next === null && restoreFocus) {
    restoreStageFocusAfterDrawerClose();
  }
}

function toggleActiveDrawer(name) {
  setActiveDrawer(activeDrawer.value === name ? null : name);
}

function closeActiveDrawer(onlyName = null, opts = {}) {
  if (activeDrawer.value === null) return;
  if (onlyName && activeDrawer.value !== onlyName) return;
  setActiveDrawer(null, opts);
}

const toggleDrawer = () => toggleActiveDrawer('settings');
const closeDrawer = () => closeActiveDrawer('settings');
const toggleFileDrawer = () => toggleActiveDrawer('files');
const closeFileDrawer = () => closeActiveDrawer('files');
const toggleHudCustomizer = () => toggleActiveDrawer('hud');
const closeHudCustomizer = () => closeActiveDrawer('hud');

function openHudCustomizer() {
  if (isStreaming.value) {
    quickDrawerRef.value?.setActiveTab?.('toolbar');
    setActiveDrawer('settings');
    return;
  }
  setActiveDrawer('hud');
}

function handleShortcut(action, payload = null) {
  if (action === 'quit') {
    streamCtx?.disconnectStream();
  } else if (action === 'stats') {
    showPerfOverlay.value = !showPerfOverlay.value;
    showHudToast(showPerfOverlay.value ? 'Perf Overlay: ON' : 'Perf Overlay: OFF');
  } else if (action === 'pointer_lock') {
    streamCtx?.togglePointerLock();
  } else if (action === 'fullscreen') {
    streamCtx?.toggleFullscreen();
  } else if (action === 'mouse_mode') {
    form.mouseMode = form.mouseMode === 'gaming' ? 'desktop' : 'gaming';
    showHudToast(`Mouse: ${form.mouseMode === 'gaming' ? 'Gaming' : 'Desktop'}`);
  } else if (action === 'drawer') {
    toggleDrawer();
  } else if (action === 'soft_keyboard') {
    viewportCtx.toggleSoftKeyboard(payload);
  }
}

let configRequest;
async function loadConfig() {
  configRequest?.abort();
  configRequest = new AbortController();
  const { signal } = configRequest;
  loadingConfig.value = true;
  errorMsg.value = '';
  try {
    const cfg = await fetchWebRtcConfig(signal);
    if (signal.aborted) return;
    serverConfig.hostName = typeof cfg.hostName === 'string' ? cfg.hostName.trim() : '';
    serverConfig.platform = typeof cfg.platform === 'string' ? cfg.platform.trim().toLowerCase() : '';
    serverConfig.capabilities = normalizeServerCapabilities(cfg);
    clampFormToHostLimits(form, serverConfig);
    if (serverConfig.platform) {
      const activeProf = customButtonsState.profiles.find((p) => p.id === customButtonsState.activeProfileId);
      if (!hadSavedCustomButtons || !activeProf || isBuiltinProfileMismatchedForHost(activeProf, serverConfig.platform)) {
        customButtonsState.activeProfileId = getRecommendedProfileId(customButtonsState.profiles, {
          isTouch: isCoarsePointer,
          hostPlatform: serverConfig.platform,
        });
      }
    }
    serverConfig.apps = Array.isArray(cfg.apps) ? cfg.apps : [];
    // Upgrade a saved list position once, before a later catalog refresh can reorder it.
    const legacyApp = serverConfig.apps.find((app) => app.index === form.appid);
    if (legacyApp?.id != null) form.appid = selectedAppId(serverConfig.apps, form.appid);
    serverConfig.codecs = Array.isArray(cfg.codecs) && cfg.codecs.length > 0 ? cfg.codecs : ['h264'];
    const displaySnap = normalizeHostDisplays(cfg.displays, cfg.activeDisplayIndex);
    serverConfig.displays = displaySnap.displays;
    if (displaySnap.activeIndex >= 0) {
      displaysCtx.activeDisplayIndex.value = displaySnap.activeIndex;
    } else if (!isStreaming.value) {
      displaysCtx.activeDisplayIndex.value = -1;
    }
    serverConfig.hostCursor = cfg.hostCursor !== false;
    if (streamCtx) {
      streamCtx.hostCursorEnabled.value = serverConfig.hostCursor;
    }
    serverConfig.activeSessions = Number(cfg.activeSessions) || 0;
    serverConfig.runningAppId = Number(cfg.runningAppId) || 0;
    serverConfig.runningAppName = typeof cfg.runningAppName === 'string' ? cfg.runningAppName : '';
    serverConfig.sessions = Array.isArray(cfg.sessions) ? cfg.sessions : [];
    serverConfig.activeResolution =
      cfg.activeResolution &&
      typeof cfg.activeResolution === 'object' &&
      Number(cfg.activeResolution.width) > 0 &&
      Number(cfg.activeResolution.height) > 0
        ? {
            width: Number(cfg.activeResolution.width),
            height: Number(cfg.activeResolution.height),
            fps: Number(cfg.activeResolution.fps) || 0,
            scale: Number(cfg.activeResolution.scale) || 1.0,
          }
        : null;
    serverConfig.micEnabled = serverConfig.capabilities.mic;
    serverConfig.clipboardEnabled = serverConfig.capabilities.clipboard;
    serverConfig.clipboardBlobSupported = Boolean(cfg?.capabilities?.clipboardBlob);
    serverConfig.clipboardAck = Boolean(cfg?.capabilities?.clipboardAck);
    serverConfig.defaultPacketsize = Number(cfg.defaultPacketsize) || 1200;
    serverConfig.iceServers = Array.isArray(cfg.iceServers) ? cfg.iceServers : [];
    serverConfig.hasTurnRelay = Boolean(cfg.hasTurnRelay);

  } catch (err) {
    if (!signal.aborted) errorMsg.value = err?.message || 'Failed to load WebRTC configuration';
  } finally {
    if (!signal.aborted) loadingConfig.value = false;
  }
}

streamCtx = useStreamSession({
  form,
  serverConfig,
  t,
  playRootRef,
  stageRef,
  videoRef,
  canvasRef,
  customOverlayRef,
  isHudElement,
  hudState,
  hudKeysOpen,
  activeDrawer,
  hudEdgeHidden,
  customButtonsEditing,
  closeActiveDrawer,
  closeDrawer,
  clampHudPosition,
  showHudToast,
  clearHudToast,
  errorMsg,
  warningMsg,
  clipboardController,
  handleIncomingClipboardFileOffer,
  dismissClipboardFileOffer,
  resetClipboardFileOffersMuted: () => {
    clipboardFileOffersMuted.value = false;
  },
  clearFileOfferDownloadTimers,
  loadConfig,
  displaysCtx,
  viewportCtx,
  isStatsUiVisible,
  resetStickyMods,
  handleShortcut,
  isUnmounted: () => isUnmounted,
  streamState,
});

const {
  activeDisplayIndex,
  displaysRefreshing,
  refreshHostDisplays,
  switchHostDisplay,
} = displaysCtx;

const {
  windowSize,
  softKeyboardOpen,
  keyboardLiftY,
  isPinchingViewport,
  isViewportResetting,
  viewport,
  touchRipples,
  isPortraitSplitActive,
  windowResolution,
  videoStyle,
  isViewportTransformActive,
  viewportStyle,
  resetViewportZoom,
  onViewportTransitionEnd,
  handleCustomKbAnchorUpdate,
  toggleSoftKeyboard,
  onSoftKbFocus,
  onSoftKbBlur,
  onSoftKbCompositionStart,
  onSoftKbCompositionEnd,
  onSoftKbInput,
  onSoftKbKeyDown,
  onVisualViewportChange,
  onResize,
  onOrientationChange,
} = viewportCtx;

const {
  activeSession,
  connecting,
  disconnectingAll,
  connectionState,
  reconnecting,
  reconnectState,
  adaptiveResState,
  liveBitrateMbps,
  liveScale,
  scaleUpdating,
  abrPulse,
  micMuted,
  hasActiveMic,
  hostCursorEnabled,
  localCursorSupported,
  effectiveCursorMode,
  stageCursorStyle,
  localCursorShape,
  virtualCursorPos,
  useVirtualTouchCursor,
  syncVirtualCursorScreenPos,
  isFullscreen,
  isPointerLocked,
  webglActive,
  shouldUseWebGlCanvas,
  currentStreamResolution,
  logicalPreview,
  liveLogicalPreview,
  isExactOneToOne,
  negotiatedSummary,
  startStream,
  reconnectStream,
  applyVideoProfileInStream,
  disconnectStream,
  disconnectAllSessions,
  toggleScaleMode,
  toggleRenderer,
  toggleAudioMute,
  onVolumeChange,
  toggleMicMute,
  commitLiveBitrate,
  toggleLiveAbr,
  toggleLiveAdaptiveResolution,
  fitWindowNow,
  applyLiveResolution,
  selectLiveScale,
  onSharpnessChange,
  toggleHostCursor,
  selectCursorMode,
  toggleFullscreen,
  togglePointerLock,
  requestIdr,
  onFullscreenChange,
  onWindowFocus,
  onWindowBlur,
  onPageUnload,
  onPageHide,
  onPageShow,
  onVisibilityChange,
  onNetworkOnline,
  onNetworkOffline,
} = streamCtx;

const showVirtualTouchCursor = computed(
  () =>
    isStreaming.value &&
    !customButtonsEditing.value &&
    useVirtualTouchCursor.value &&
    virtualCursorPos.visible &&
    localCursorShape.value?.visible !== false
);

const virtualCursorStyle = computed(() => {
  const shape = localCursorShape.value;
  const hotX = shape?.dataUrl ? shape.hotX : 2;
  const hotY = shape?.dataUrl ? shape.hotY : 2;
  const x = Math.round(virtualCursorPos.screenX - hotX);
  const y = Math.round(virtualCursorPos.screenY - hotY);
  return {
    transform: `translate3d(${x}px, ${y}px, 0)`,
  };
});

function handleViewportTransitionEnd(e) {
  onViewportTransitionEnd(e);
  if (useVirtualTouchCursor.value) {
    syncVirtualCursorScreenPos();
  }
}

// Debounced localStorage persistence so high-frequency pointermove drags / slider scrubs
// never trigger 60-120Hz synchronous JSON.stringify + disk writes on the main thread.
let hudSaveTimer = null;
let cbSaveTimer = null;

function flushPendingUiSaves() {
  if (hudSaveTimer) {
    clearTimeout(hudSaveTimer);
    hudSaveTimer = null;
    saveHudConfig(hudConfig);
  }
  if (cbSaveTimer) {
    clearTimeout(cbSaveTimer);
    cbSaveTimer = null;
    saveCustomButtonsState(customButtonsState);
  }
}

function scheduleHudConfigSave() {
  if (hudSaveTimer) clearTimeout(hudSaveTimer);
  hudSaveTimer = setTimeout(() => {
    hudSaveTimer = null;
    saveHudConfig(hudConfig);
  }, 300);
}

function scheduleCustomButtonsSave() {
  if (cbSaveTimer) clearTimeout(cbSaveTimer);
  cbSaveTimer = setTimeout(() => {
    cbSaveTimer = null;
    saveCustomButtonsState(customButtonsState);
  }, 300);
}

// HUD config & position management
watch(
  hudConfig,
  () => {
    scheduleHudConfigSave();
    nextTick(() => {
      clampHudPosition();
    });
  },
  { deep: true }
);

watch(form, () => savePlaySettings(form));

watch(
  customButtonsState,
  () => {
    scheduleCustomButtonsSave();
  },
  { deep: true }
);

watch(hudKeysOpen, () => {
  nextTick(() => {
    clampHudPosition();
  });
});

function resetHudConfig() {
  applyHudPreset(hudConfig, isCoarsePointer ? 'mobile' : 'full', { includeTheme: true });
}

function releaseStickyModsOnly() {
  const inputHandler = streamCtx.getInputHandler();
  for (const [name, vk] of Object.entries(STICKY_MOD_VKS)) {
    if (stickyMods[name]) {
      stickyMods[name] = false;
      inputHandler?.setVirtualModifier(vk, false, getStickyModMask());
    }
  }
}

function setHudState(nextState) {
  hudState.value = nextState;
  if (nextState !== 'expanded') {
    hudKeysOpen.value = false;
    releaseStickyModsOnly();
  }
  nextTick(() => {
    clampHudPosition();
  });
}

function onSaveHudPosition(payload) {
  const orientation = payload?.orientation || getViewportOrientation(windowSize.width, windowSize.height);
  saveHudPosition(hudPos, { orientation });
}

function resetHudPosition() {
  const orientation = getViewportOrientation(windowSize.width, windowSize.height);
  hudPos.custom = false;
  hudPos.x = 0;
  hudPos.y = 10;
  hudPos.rx = undefined;
  hudPos.ry = undefined;
  hudPos.dock = 'none';
  if (hudPos.orientations && typeof hudPos.orientations === 'object') {
    delete hudPos.orientations[orientation];
  }
  saveHudPosition(hudPos, { orientation });
}

// Form defaults, presets & full backup
function resetDefaults() {
  const currentAppId = form.appid;
  Object.assign(form, createDefaultPlayForm({ isCoarsePointer }));
  form.appid = currentAppId;
}

function applyScenePreset(preset) {
  applyScenePresetToForm(form, preset, availableCodecs.value);
  const label = preset?.builtin && preset?.i18nKey ? t(preset.i18nKey) : preset?.name || '';
  showHudToast(t('play.preset_applied_toast', { name: label }));
}

function saveScenePreset(name) {
  const created = createScenePresetFromForm(name, form);
  if (!created) return;
  customScenePresets.value = [...customScenePresets.value, created];
  saveCustomScenePresets(customScenePresets.value);
  showHudToast(t('play.preset_saved_toast', { name: created.name }));
}

function removeScenePreset(id) {
  const target = customScenePresets.value.find((p) => p.id === id);
  customScenePresets.value = deleteCustomScenePreset(customScenePresets.value, id);
  saveCustomScenePresets(customScenePresets.value);
  if (target) {
    showHudToast(t('play.preset_deleted_toast', { name: target.name }));
  }
}

function exportFullBackup() {
  const payload = exportFullPlayBackup({
    form,
    customPresets: customScenePresets.value,
    hudConfig,
    customButtons: customButtonsState,
  });
  try {
    const json = JSON.stringify(payload, null, 2);
    const blob = new Blob([json], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `mizar-play-backup-${new Date().toISOString().slice(0, 10)}.json`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
    showHudToast(t('play.backup_exported_toast'));
  } catch (_) {
    warningMsg.value = t('play.backup_import_failed');
  }
}

function importFullBackup(rawText) {
  const parsed = parseFullPlayBackup(rawText);
  if (!parsed.ok || !parsed.data) {
    warningMsg.value = t('play.backup_import_failed');
    return;
  }
  const currentAppId = form.appid;
  if (parsed.data.settings) {
    Object.assign(form, parsed.data.settings);
    form.appid = currentAppId;
  }
  if (parsed.data.scenePresets) {
    customScenePresets.value = parsed.data.scenePresets;
    saveCustomScenePresets(customScenePresets.value);
  }
  if (parsed.data.hudConfig) {
    Object.assign(hudConfig, parsed.data.hudConfig);
    saveHudConfig(hudConfig);
  }
  if (parsed.data.customButtons) {
    Object.assign(customButtonsState, parsed.data.customButtons);
    saveCustomButtonsState(customButtonsState);
  }
  showHudToast(t('play.backup_imported_toast'));
}

// Touch mode, virtual keys & host actions
function selectTouchMode(mode) {
  if (mode !== 'ios' && mode !== 'trackpad' && mode !== 'direct') return;
  form.touchMode = mode;
  if (mode === 'trackpad') {
    showHudToast('Mouse / Trackpad Mode');
  } else if (mode === 'direct') {
    showHudToast('Direct Click / Drag Mode');
  } else {
    showHudToast('iOS Native Touch Mode');
  }
}

function toggleTouchMode() {
  if (form.touchMode === 'ios') selectTouchMode('trackpad');
  else if (form.touchMode === 'trackpad') selectTouchMode('direct');
  else selectTouchMode('ios');
}

function holdMouse(btn, down) {
  streamCtx.getInputHandler()?.setMouseButton(btn, down);
}

function toggleStickyMod(name, vk) {
  stickyMods[name] = !stickyMods[name];
  streamCtx.getInputHandler()?.setVirtualModifier(vk, stickyMods[name], getStickyModMask());
}

function tapKey(vk) {
  streamCtx.getInputHandler()?.sendKeyTap(vk, getStickyModMask());
}

function sendMacCombo(modVks, keyVk, mask) {
  streamCtx.getInputHandler()?.sendKeyCombo(modVks, keyVk, mask);
}

function startHostSwitcher(spec) {
  closeActiveDrawer(null, { restoreFocus: true });
  nextTick(() => {
    customOverlayRef.value?.startQuickSwitcher?.(spec);
  });
}

function sendHostAction(action) {
  if (streamCtx.getSession()?.sendHostAction(action)) {
    showHudToast(t('play.host_action_sent', { action }));
  }
}

function syncClipboardToHost(explicit = false) {
  if (explicit) {
    return clipboardController.syncBidirectional(true);
  }
  return clipboardController.syncToHost(false);
}

// Custom buttons bridge
function toggleCustomButtons() {
  customButtonsState.enabled = !customButtonsState.enabled;
  if (!customButtonsState.enabled) {
    customButtonsEditing.value = false;
    customOverlayRef.value?.releaseAllVirtualInputs();
  }
}

function toggleCustomButtonsEdit() {
  if (!customButtonsEditing.value) {
    customButtonsState.enabled = true;
    closeActiveDrawer(null, { restoreFocus: false });
    customButtonsEditing.value = true;
  } else {
    customButtonsEditing.value = false;
  }
}

function openCustomButtonsEditFromDrawer() {
  customButtonsState.enabled = true;
  closeActiveDrawer(null, { restoreFocus: false });
  customButtonsEditing.value = true;
}

async function openCustomProfileManagerFromDrawer() {
  customButtonsState.enabled = true;
  closeActiveDrawer(null, { restoreFocus: false });
  await nextTick();
  customOverlayRef.value?.openProfileManager?.();
}

async function openCustomTransferFromDrawer(mode = 'export') {
  customButtonsState.enabled = true;
  closeActiveDrawer(null, { restoreFocus: false });
  await nextTick();
  customOverlayRef.value?.openTransferDialog?.(mode);
}

function selectCustomProfile(profileId) {
  customButtonsState.activeProfileId = profileId;
  if (!customButtonsState.enabled) {
    customButtonsState.enabled = true;
  }
}

function handleCustomClientAction(payload) {
  const action = typeof payload === 'string' ? payload : payload?.action;
  const anchor = typeof payload === 'object' ? payload?.anchor : null;
  switch (action) {
    case 'soft_keyboard':
      toggleSoftKeyboard(anchor);
      break;
    case 'touch_mode':
      toggleTouchMode();
      break;
    case 'clipboard_sync':
      syncClipboardToHost(true);
      break;
    case 'clipboard_copy':
      clipboardController.triggerVirtualCopy();
      break;
    case 'clipboard_paste':
      clipboardController.triggerVirtualPaste();
      break;
    case 'reset_zoom':
      resetViewportZoom();
      break;
    case 'fullscreen':
      toggleFullscreen();
      break;
    case 'quick_settings':
      toggleDrawer();
      break;
    case 'pointer_lock':
      togglePointerLock();
      break;
    default:
      break;
  }
}

// File drag-and-drop onto stage
function hasDraggedFilesEvent(e) {
  const types = e.dataTransfer?.types;
  return serverConfig.capabilities.fileTransfer && Boolean(types && Array.from(types).includes('Files'));
}

function onStageDragEnter(e) {
  if (!hasDraggedFilesEvent(e)) return;
  stageDragDepth += 1;
  stageDragActive.value = true;
}

function onStageDragOver(e) {
  if (!hasDraggedFilesEvent(e)) return;
  if (e.dataTransfer) e.dataTransfer.dropEffect = 'copy';
  stageDragActive.value = true;
}

function onStageDragLeave(e) {
  if (!hasDraggedFilesEvent(e)) return;
  stageDragDepth = Math.max(0, stageDragDepth - 1);
  if (stageDragDepth === 0) stageDragActive.value = false;
}

function onStageDrop(e) {
  stageDragDepth = 0;
  stageDragActive.value = false;
  const files = e.dataTransfer?.files;
  if (serverConfig.capabilities.fileTransfer && files && files.length > 0) {
    fileDrawerRef.value?.enqueueFiles(files);
  }
}

// Document-level lifecycle & clipboard listeners (stage-only zoom/gesture/select listeners
// are dynamically attached/detached via AbortController inside useStageViewport).
const onWindowPaste = (e) => clipboardController.onWindowPaste(e);
const onWindowCopy = (e) => clipboardController.onWindowCopy(e);
const onWindowCut = (e) => clipboardController.onWindowCut(e);
const onWindowPointerDown = () => clipboardController.onWindowPointerDown();

let mountListenersAbort = null;

onMounted(() => {
  const initialOri = getViewportOrientation(windowSize.width, windowSize.height);
  const loadedHudPos = loadHudPosition({ orientation: initialOri });
  hudPos.custom = Boolean(loadedHudPos.custom);
  hudPos.x = Number.isFinite(loadedHudPos.x) ? loadedHudPos.x : 0;
  hudPos.y = Number.isFinite(loadedHudPos.y) ? loadedHudPos.y : 10;
  hudPos.rx = Number.isFinite(loadedHudPos.rx) ? loadedHudPos.rx : undefined;
  hudPos.ry = Number.isFinite(loadedHudPos.ry) ? loadedHudPos.ry : undefined;
  hudPos.dock = typeof loadedHudPos.dock === 'string' ? loadedHudPos.dock : 'none';
  hudPos.orientations =
    loadedHudPos.orientations && typeof loadedHudPos.orientations === 'object'
      ? { ...loadedHudPos.orientations }
      : null;

  loadConfig();
  clipboardController.initPermissionMonitor();

  mountListenersAbort = new AbortController();
  const { signal } = mountListenersAbort;
  window.addEventListener('resize', onResize, { signal });
  window.addEventListener('orientationchange', onOrientationChange, { signal });
  window.visualViewport?.addEventListener('resize', onVisualViewportChange, { signal });
  window.visualViewport?.addEventListener('scroll', onVisualViewportChange, { signal });
  window.addEventListener('beforeunload', onPageUnload, { signal });
  window.addEventListener('pagehide', onPageHide, { signal });
  window.addEventListener('pageshow', onPageShow, { signal });
  window.addEventListener('online', onNetworkOnline, { signal });
  window.addEventListener('offline', onNetworkOffline, { signal });
  document.addEventListener('visibilitychange', onVisibilityChange, { signal });
  window.addEventListener('focus', onWindowFocus, { signal });
  window.addEventListener('blur', onWindowBlur, { signal });
  window.addEventListener('pointerdown', onWindowPointerDown, { capture: true, signal });
  document.addEventListener('copy', onWindowCopy, { signal });
  document.addEventListener('cut', onWindowCut, { signal });
  document.addEventListener('paste', onWindowPaste, { signal });
  document.addEventListener('fullscreenchange', onFullscreenChange, { signal });
});

onBeforeUnmount(() => {
  isUnmounted = true;
  emit('streaming-change', false);
  flushPendingUiSaves();
  configRequest?.abort();
  mountListenersAbort?.abort();
  mountListenersAbort = null;
  clipboardController.destroy();
  dismissClipboardFileOffer();
  clearFileOfferDownloadTimers();
  clearTimeout(toastTimer);
  viewportCtx.disposeViewport();
  streamCtx.disposeSession();
});
</script>

<style scoped>
.play-root:fullscreen {
  background: #000;
}

.play-stage {
  position: fixed;
  inset: 0;
  z-index: 0;
  background: #000;
  display: flex;
  align-items: center;
  justify-content: center;
  outline: none;
  overflow: hidden;
  user-select: none;
  -webkit-user-select: none;
  touch-action: none;
}

.play-overlay-root {
  position: fixed;
  inset: 0;
  z-index: 1;
  pointer-events: none;
}

/* Safari/WebKit requires a 3D-promoted overlay root so UI stays above hardware <video>;
   avoid promoting a full-viewport 4K compositor layer on Chromium/Desktop where it can
   demote DirectComposition/MPO or CoreAnimation video overlays. */
.play-overlay-root.play-overlay-root-safari {
  transform: translateZ(0);
}

@supports (-webkit-touch-callout: none) {
  .play-overlay-root {
    transform: translateZ(0);
  }
}

.play-stage.play-hide-cursor,
.play-stage.play-hide-cursor .play-video,
.play-stage.play-hide-cursor .play-canvas {
  cursor: none !important;
}

.play-stage.play-local-cursor,
.play-stage.play-local-cursor .play-video,
.play-stage.play-local-cursor .play-canvas {
  cursor: var(--play-synced-cursor, auto);
}

.play-viewport {
  position: relative;
  z-index: 0;
  width: 100%;
  height: 100%;
  display: flex;
  align-items: center;
  justify-content: center;
}

.play-viewport.play-viewport-safari {
  isolation: isolate;
}

@supports (-webkit-touch-callout: none) {
  .play-viewport {
    isolation: isolate;
  }
}

.play-viewport-active {
  will-change: transform;
}

.play-viewport-smooth {
  transition: transform 220ms cubic-bezier(0.2, 0.8, 0.2, 1);
}

.play-video {
  position: relative;
  z-index: 1;
  width: 100%;
  height: 100%;
  object-fit: contain;
  display: block;
  background: #000;
}

.play-canvas {
  position: absolute;
  z-index: 2;
  display: block;
  pointer-events: none;
  background: #000;
}

.play-stage-portrait-split .play-viewport {
  align-items: flex-start;
  justify-content: center;
  padding-top: calc(env(safe-area-inset-top, 0px) + 52px);
  box-sizing: border-box;
}

.play-stage-portrait-split .play-video {
  width: 100%;
  height: auto;
  max-height: 58%;
  box-shadow: 0 1px 0 rgba(255, 255, 255, 0.08);
}

.play-global-toast {
  position: fixed;
  top: max(14px, calc(env(safe-area-inset-top) + 10px));
  left: 50%;
  transform: translateX(-50%);
  z-index: var(--play-z-modal);
  pointer-events: none;
  padding: 6px 14px;
  border-radius: var(--play-radius-pill);
  background: var(--play-surface-bar-solid);
  color: var(--play-text);
  font-size: 12px;
  border: 1px solid var(--play-border-strong);
  box-shadow: var(--play-shadow-bar);
  max-width: calc(100vw - 24px);
  text-align: center;
}

.play-soft-kb-proxy {
  position: fixed;
  left: -9999px;
  top: 0;
  width: 1px;
  height: 1px;
  opacity: 0;
  font-size: 16px;
  pointer-events: none;
}

.play-virtual-cursor {
  position: fixed;
  left: 0;
  top: 0;
  z-index: 2;
  pointer-events: none;
  will-change: transform;
  transform-origin: 0 0;
}

.play-virtual-cursor-img,
.play-virtual-cursor-fallback {
  display: block;
  pointer-events: none;
  user-select: none;
  -webkit-user-select: none;
}

.play-virtual-cursor-fallback {
  filter: drop-shadow(0 1px 2px rgba(0, 0, 0, 0.45));
}

.play-touch-ripples {
  position: fixed;
  inset: 0;
  pointer-events: none;
  z-index: 25;
  overflow: hidden;
}

.play-touch-ripple {
  position: fixed;
  width: 34px;
  height: 34px;
  margin-left: -17px;
  margin-top: -17px;
  border-radius: 50%;
  pointer-events: none;
  will-change: transform, opacity;
}

.play-touch-ripple-down {
  border: 1.5px solid rgba(255, 255, 255, 0.55);
  background: rgba(255, 255, 255, 0.14);
  animation: play-ripple-down 0.32s cubic-bezier(0.22, 1, 0.36, 1) forwards;
}

.play-touch-ripple-longpress {
  width: 54px;
  height: 54px;
  margin-left: -27px;
  margin-top: -27px;
  border: 2px solid rgba(10, 132, 255, 0.9);
  background: rgba(10, 132, 255, 0.18);
  animation: play-ripple-longpress 0.48s cubic-bezier(0.22, 1, 0.36, 1) forwards;
}

@keyframes play-ripple-down {
  from {
    transform: scale(0.55);
    opacity: 0.78;
  }
  to {
    transform: scale(1.25);
    opacity: 0;
  }
}

@keyframes play-ripple-longpress {
  0% {
    transform: scale(0.65);
    opacity: 0.95;
  }
  55% {
    transform: scale(1.12);
    opacity: 0.85;
  }
  100% {
    transform: scale(1.45);
    opacity: 0;
  }
}
</style>
