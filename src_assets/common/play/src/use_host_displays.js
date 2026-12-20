import { ref } from 'vue';
import { normalizeHostDisplays } from './webrtc_session.js';

/**
 * Manages live host display topology and active display tracking.
 * Relies on server-pushed `{ type: 'displays' }` control messages plus explicit
 * `list_displays` requests on channel open / drawer open (zero blind polling timers).
 */
export function useHostDisplays({ serverConfig, isStreaming, getSession, showHudToast, isUnmounted }) {
  const activeDisplayIndex = ref(-1);
  const displaysRefreshing = ref(false);

  function applyHostDisplaysSnapshot(rawDisplays, activeIndexRaw = -1) {
    const snap = normalizeHostDisplays(rawDisplays, activeIndexRaw);
    serverConfig.displays = snap.displays;
    if (snap.activeIndex >= 0) {
      activeDisplayIndex.value = snap.activeIndex;
    } else if (
      activeDisplayIndex.value >= 0 &&
      snap.displays.length > 0 &&
      !snap.displays.some((d) => d.index === activeDisplayIndex.value)
    ) {
      activeDisplayIndex.value = -1;
    }
  }

  function refreshHostDisplays() {
    if (isUnmounted?.()) return;
    const session = getSession?.();
    if (isStreaming.value && session?.requestDisplays?.()) {
      displaysRefreshing.value = true;
      return;
    }
    displaysRefreshing.value = false;
  }

  function handleDisplaysChanged(msg) {
    displaysRefreshing.value = false;
    applyHostDisplaysSnapshot(msg?.displays, msg?.activeIndex);
  }

  function handleDisplaySwitched(msg) {
    if (typeof msg?.index === 'number') {
      activeDisplayIndex.value = msg.index;
      const matched = serverConfig.displays.find((d) => d.index === msg.index);
      const suffix = matched?.label ? ` (${matched.label})` : '';
      showHudToast?.(`Display #${msg.index + 1}${suffix}`);
    }
  }

  function switchHostDisplay(idx) {
    const session = getSession?.();
    if (session?.switchDisplay(idx)) {
      activeDisplayIndex.value = idx;
      const matched = serverConfig.displays.find((d) => d.index === idx);
      const suffix = matched?.label ? ` (${matched.label})` : '';
      showHudToast?.(`Switching to Display #${idx + 1}${suffix}...`);
    }
  }

  function resetDisplayState() {
    displaysRefreshing.value = false;
    activeDisplayIndex.value = -1;
  }

  return {
    activeDisplayIndex,
    displaysRefreshing,
    applyHostDisplaysSnapshot,
    refreshHostDisplays,
    handleDisplaysChanged,
    handleDisplaySwitched,
    switchHostDisplay,
    resetDisplayState,
  };
}
