import { computed, nextTick, reactive, ref, watch } from 'vue';
import {
  PORTRAIT_SPLIT_TOP_OFFSET_PX,
  buildStreamingViewportContent,
  computeKeyboardLift,
  computeVideoPresentationStyle,
  computeViewportGesture,
  computeWindowResolution,
} from './play_settings.js';

const VIEWPORT_RESET_FALLBACK_MS = 280;

/**
 * Owns stage geometry, portrait-split adaptation, viewport zoom/pan, soft keyboard proxy
 * + visualViewport lift, touch ripples, streaming document chrome, and stage-only global
 * listeners scoped strictly to `isStreaming` via AbortController.
 */
export function useStageViewport({
  form,
  negotiated,
  stats,
  isStreaming,
  connectionLost,
  multiSessionResizeLocked,
  getSession,
  getInputHandler,
  stageRef,
  viewportRef,
  softKeyboardRef,
  isHudElement,
  clipboardController,
  clampHudPosition,
  showHudToast,
  isUnmounted,
}) {
  const windowSize = reactive({
    width: typeof window !== 'undefined' ? window.innerWidth : 1920,
    height: typeof window !== 'undefined' ? window.innerHeight : 1080,
    dpr: typeof window !== 'undefined' ? window.devicePixelRatio || 1 : 1,
  });

  const portraitSplitTopInsetPx = ref(PORTRAIT_SPLIT_TOP_OFFSET_PX);
  const softKeyboardOpen = ref(false);
  const keyboardLiftY = ref(0);
  const isPinchingViewport = ref(false);
  const isViewportResetting = ref(false);
  const viewport = reactive({ scale: 1, panX: 0, panY: 0 });
  const touchRipples = ref([]);

  let nextTouchRippleId = 1;
  const touchRippleTimers = new Set();
  let softKbComposing = false;
  let lastTouchAnchorY = typeof window !== 'undefined' ? Math.round(window.innerHeight * 0.5) : 400;
  let keyboardAnchorY = lastTouchAnchorY;
  let baselineViewportHeight = typeof window !== 'undefined' ? window.innerHeight : 1080;
  let pinchResetTimer = null;
  let viewportResetTimer = null;
  let kbFallbackTimer = null;
  let resizeTimer = null;
  let orientationTimer = null;
  let defaultThemeColor = '#0f172a';
  let defaultViewportContent = '';
  let stageListenersAbort = null;
  let dprMediaQuery = null;
  let dprChangeListener = null;

  const isPortraitSplitViewport = computed(
    () => Boolean(form.portraitSplitLayout) && windowSize.width < windowSize.height
  );

  const isPortraitSplitActive = computed(() => isStreaming.value && isPortraitSplitViewport.value);

  const windowResolution = computed(() =>
    computeWindowResolution(windowSize.width, windowSize.height, windowSize.dpr, {
      portraitSplit: isPortraitSplitViewport.value,
      topInsetPx: portraitSplitTopInsetPx.value,
    })
  );

  const effectiveVideoFitMode = computed(() =>
    form.scaleMode === 'native' ? 'contain' : form.videoFitMode || 'contain'
  );

  /** @type {import('vue').ComputedRef<import('vue').CSSProperties>} */
  const videoStyle = computed(() =>
    /** @type {import('vue').CSSProperties} */ (
      computeVideoPresentationStyle({
        scaleMode: form.scaleMode,
        videoFitMode: form.videoFitMode,
        videoWidth: stats.videoWidth || negotiated.value?.width || 0,
        videoHeight: stats.videoHeight || negotiated.value?.height || 0,
        viewportWidth: windowSize.width,
        viewportHeight: windowSize.height,
        dpr: windowSize.dpr,
        portraitSplit: isPortraitSplitActive.value,
      })
    )
  );

  const viewportTransform = computed(() => {
    const tx = Math.round(viewport.panX * 10) / 10;
    const ty = Math.round((viewport.panY + keyboardLiftY.value) * 10) / 10;
    const sc = Math.round(viewport.scale * 1000) / 1000;
    const hasOffset = tx !== 0 || ty !== 0 || Math.abs(sc - 1) >= 0.005;
    return { tx, ty, sc, hasOffset };
  });

  const isViewportTransformActive = computed(
    () => isPinchingViewport.value || viewportTransform.value.hasOffset
  );

  const viewportStyle = computed(() => {
    const { tx, ty, sc, hasOffset } = viewportTransform.value;
    if (!hasOffset) {
      return {};
    }
    return {
      transform: `translate3d(${tx}px, ${ty}px, 0) scale(${sc})`,
      transformOrigin: '50% 50%',
    };
  });

  function clearTouchRipples() {
    for (const timer of touchRippleTimers) {
      clearTimeout(timer);
    }
    touchRippleTimers.clear();
    touchRipples.value = [];
  }

  function pushTouchRipple(fb) {
    if (!fb || !Number.isFinite(fb.x) || !Number.isFinite(fb.y) || isUnmounted?.()) return;
    const id = nextTouchRippleId++;
    const kind = fb.kind === 'longpress' ? 'longpress' : 'down';
    touchRipples.value.push({ id, x: fb.x, y: fb.y, kind });
    if (touchRipples.value.length > 6) {
      touchRipples.value.shift();
    }
    const timer = setTimeout(() => {
      touchRippleTimers.delete(timer);
      touchRipples.value = touchRipples.value.filter((r) => r.id !== id);
    }, kind === 'longpress' ? 520 : 340);
    touchRippleTimers.add(timer);
  }

  function measurePortraitSplitTopInset() {
    if (typeof window === 'undefined' || !viewportRef.value || !isPortraitSplitActive.value) {
      portraitSplitTopInsetPx.value = PORTRAIT_SPLIT_TOP_OFFSET_PX;
      return;
    }
    const padTop = Number.parseFloat(window.getComputedStyle(viewportRef.value).paddingTop);
    portraitSplitTopInsetPx.value =
      Number.isFinite(padTop) && padTop > 0 ? Math.round(padTop) : PORTRAIT_SPLIT_TOP_OFFSET_PX;
  }

  function syncWindowMetrics() {
    if (typeof window === 'undefined') return;
    const stageRect = stageRef.value?.getBoundingClientRect?.();
    if (stageRect && stageRect.width > 0 && stageRect.height > 0) {
      windowSize.width = stageRect.width;
      windowSize.height = stageRect.height;
    } else {
      windowSize.width = window.innerWidth || 1920;
      windowSize.height = window.innerHeight || 1080;
    }
    windowSize.dpr = window.devicePixelRatio || 1;
    measurePortraitSplitTopInset();
  }

  function detachDprListener() {
    if (dprMediaQuery && dprChangeListener) {
      if (typeof dprMediaQuery.removeEventListener === 'function') {
        dprMediaQuery.removeEventListener('change', dprChangeListener);
      } else if (typeof dprMediaQuery.removeListener === 'function') {
        dprMediaQuery.removeListener(dprChangeListener);
      }
    }
    dprMediaQuery = null;
    dprChangeListener = null;
  }

  function watchDevicePixelRatio() {
    detachDprListener();
    if (typeof window === 'undefined' || typeof window.matchMedia !== 'function') return;
    const dpr = window.devicePixelRatio || 1;
    try {
      const mq = window.matchMedia(`(resolution: ${dpr}dppx)`);
      const onDprChange = () => {
        watchDevicePixelRatio();
        onResize();
      };
      if (typeof mq.addEventListener === 'function') {
        mq.addEventListener('change', onDprChange, { once: true });
      } else if (typeof mq.addListener === 'function') {
        mq.addListener(onDprChange);
      }
      dprMediaQuery = mq;
      dprChangeListener = onDprChange;
    } catch (_) {
      // Ignore matchMedia syntax errors on legacy environments
    }
  }

  function syncBaselineViewportHeight() {
    if (typeof window === 'undefined') return;
    baselineViewportHeight = Math.max(window.innerHeight, Math.round(window.visualViewport?.height || 0));
  }

  function getPrimaryViewportMeta() {
    if (typeof document === 'undefined') return null;
    const metas = Array.from(document.querySelectorAll('meta[name="viewport"]'));
    if (metas.length === 0) return null;
    const primary =
      metas.find((meta) => /viewport-fit\s*=\s*cover/i.test(meta.getAttribute('content') || '')) ||
      metas[metas.length - 1];
    for (const meta of metas) {
      if (meta !== primary) {
        meta.remove();
      }
    }
    return primary;
  }

  function applyStreamingDocumentChrome(streaming) {
    if (typeof document === 'undefined') return;
    document.documentElement.classList.toggle('play-streaming-active', Boolean(streaming));
    document.body?.classList.toggle('play-streaming-active', Boolean(streaming));
    const themeMeta = document.querySelector('meta[name="theme-color"]');
    if (themeMeta) {
      if (streaming) {
        const current = themeMeta.getAttribute('content');
        if (current && current !== '#000000') {
          defaultThemeColor = current;
        }
        themeMeta.setAttribute('content', '#000000');
      } else {
        themeMeta.setAttribute('content', defaultThemeColor || '#0f172a');
      }
    }
    const viewportMeta = getPrimaryViewportMeta();
    if (viewportMeta) {
      if (streaming) {
        const current = viewportMeta.getAttribute('content') || '';
        if (!defaultViewportContent && current) {
          defaultViewportContent = current;
        }
        viewportMeta.setAttribute('content', buildStreamingViewportContent(defaultViewportContent || current));
      } else if (defaultViewportContent) {
        viewportMeta.setAttribute('content', defaultViewportContent);
      }
    }
  }

  function detachStageGlobalListeners() {
    detachDprListener();
    if (stageListenersAbort) {
      stageListenersAbort.abort();
      stageListenersAbort = null;
    }
  }

  function attachStageGlobalListeners() {
    detachStageGlobalListeners();
    if (typeof window === 'undefined' || typeof document === 'undefined') return;
    const controller = new AbortController();
    stageListenersAbort = controller;
    const { signal } = controller;

    const onSelectOrDragStart = (e) => {
      if (!clipboardController?.shouldGuardStageEvent(e.target)) return;
      if (stageRef.value && stageRef.value.contains(e.target) && !isHudElement(e.target)) {
        e.preventDefault();
      }
    };
    const onGesture = (e) => {
      e.preventDefault();
    };
    const onMultiTouchMove = (e) => {
      if (e.touches && e.touches.length > 1) {
        e.preventDefault();
      }
    };
    const onPinchWheel = (e) => {
      if (e.ctrlKey) {
        e.preventDefault();
      }
    };
    const onFocusOut = (e) => {
      const target = e.target;
      if (!(target instanceof HTMLElement) || target === softKeyboardRef.value) return;
      const tag = target.tagName;
      if (tag !== 'INPUT' && tag !== 'SELECT' && tag !== 'TEXTAREA') return;
      requestAnimationFrame(() => {
        if (!isStreaming.value) return;
        if (window.scrollX !== 0 || window.scrollY !== 0) {
          window.scrollTo(0, 0);
        }
      });
    };

    document.addEventListener('selectstart', onSelectOrDragStart, { signal });
    document.addEventListener('dragstart', onSelectOrDragStart, { signal });
    document.addEventListener('gesturestart', onGesture, { passive: false, signal });
    document.addEventListener('gesturechange', onGesture, { passive: false, signal });
    document.addEventListener('gestureend', onGesture, { passive: false, signal });
    document.addEventListener('touchmove', onMultiTouchMove, { passive: false, signal });
    window.addEventListener('wheel', onPinchWheel, { passive: false, signal });
    document.addEventListener('focusout', onFocusOut, { signal });
    watchDevicePixelRatio();
  }

  watch(isStreaming, (streaming) => {
    applyStreamingDocumentChrome(streaming);
    if (streaming) {
      attachStageGlobalListeners();
      nextTick(() => {
        syncWindowMetrics();
      });
    } else {
      detachStageGlobalListeners();
    }
  });

  function clearResizeTimers() {
    clearTimeout(resizeTimer);
    resizeTimer = null;
    clearTimeout(orientationTimer);
    orientationTimer = null;
  }

  function maybeResizeForCurrentWindow({ force = false } = {}) {
    const session = getSession?.();
    if (!isStreaming.value || !session || softKeyboardOpen.value || multiSessionResizeLocked.value) {
      return;
    }
    syncWindowMetrics();
    const target = windowResolution.value;
    const curW = negotiated.value?.width || stats.videoWidth || 0;
    const curH = negotiated.value?.height || stats.videoHeight || 0;
    if (Math.abs(target.width - curW) < 2 && Math.abs(target.height - curH) < 2) {
      return;
    }
    if (!force && !form.dynamicResize) {
      return;
    }
    session.requestResize(target.width, target.height);
  }

  function finishViewportReset() {
    clearTimeout(viewportResetTimer);
    viewportResetTimer = null;
    isViewportResetting.value = false;
  }

  function onViewportTransitionEnd(e) {
    if (e.target === e.currentTarget && e.propertyName === 'transform' && isViewportResetting.value) {
      finishViewportReset();
    }
  }

  watch(
    () => viewportTransform.value.hasOffset,
    (active, wasActive) => {
      if (wasActive && !active && !isPinchingViewport.value && isStreaming.value && !connectionLost.value) {
        isViewportResetting.value = true;
        clearTimeout(viewportResetTimer);
        viewportResetTimer = setTimeout(finishViewportReset, VIEWPORT_RESET_FALLBACK_MS);
      } else if (active && isViewportResetting.value) {
        finishViewportReset();
      }
    }
  );

  function updateKeyboardLift(allowFallback = false) {
    clearTimeout(kbFallbackTimer);
    const vv = typeof window !== 'undefined' ? window.visualViewport : null;
    const result = computeKeyboardLift({
      softKeyboardOpen: softKeyboardOpen.value,
      isStreaming: isStreaming.value,
      keyboardLiftEnabled: form.keyboardLift,
      portraitSplitActive: isPortraitSplitActive.value,
      layoutHeight: typeof window !== 'undefined' ? window.innerHeight : 1080,
      visualViewportHeight: vv?.height,
      visualViewportTop: vv?.offsetTop || 0,
      baselineHeight: baselineViewportHeight,
      anchorY: keyboardAnchorY,
      allowFallback,
    });
    if (result.needsFallbackTimer) {
      kbFallbackTimer = setTimeout(() => updateKeyboardLift(true), 260);
      return;
    }
    keyboardLiftY.value = result.liftY;
  }

  watch(
    [isPortraitSplitActive, isStreaming],
    ([active, streaming], [wasActive, wasStreaming]) => {
      updateKeyboardLift(false);
      nextTick(() => {
        measurePortraitSplitTopInset();
        const session = getSession?.();
        if (!streaming || !session || multiSessionResizeLocked.value || softKeyboardOpen.value) {
          return;
        }
        if (!wasStreaming) {
          if (active) {
            const target = windowResolution.value;
            const curW = negotiated.value?.width || stats.videoWidth || 0;
            const curH = negotiated.value?.height || stats.videoHeight || 0;
            const isFullPortraitStream =
              curW > 0 && curH > curW && curH / curW > (target.height / Math.max(1, target.width)) * 1.15;
            if (form.resolution === 'window' || isFullPortraitStream) {
              maybeResizeForCurrentWindow({ force: true });
            }
          }
          return;
        }
        if (active === wasActive) return;
        const shouldForceAdapt = active || form.resolution === 'window';
        clearTimeout(resizeTimer);
        resizeTimer = setTimeout(() => {
          maybeResizeForCurrentWindow({ force: shouldForceAdapt });
        }, 180);
      });
    }
  );

  function handleViewportGesture(gesture) {
    isPinchingViewport.value = true;
    clearTimeout(pinchResetTimer);
    pinchResetTimer = setTimeout(() => {
      isPinchingViewport.value = false;
    }, 160);

    const next = computeViewportGesture({
      viewport,
      gesture,
      viewportWidth: (typeof window !== 'undefined' ? window.innerWidth : 1) || 1,
      viewportHeight: baselineViewportHeight || (typeof window !== 'undefined' ? window.innerHeight : 1) || 1,
    });
    viewport.scale = next.scale;
    viewport.panX = next.panX;
    viewport.panY = next.panY;
  }

  function resetViewportZoom() {
    viewport.scale = 1;
    viewport.panX = 0;
    viewport.panY = 0;
    showHudToast?.('Zoom: 1.0×');
  }

  function setTouchAnchor(pt) {
    if (pt && Number.isFinite(pt.y)) {
      lastTouchAnchorY = pt.y;
    }
  }

  function handleCustomKbAnchorUpdate(anchor) {
    if (!softKeyboardOpen.value || !anchor || !Number.isFinite(anchor.y)) return;
    keyboardAnchorY = anchor.y;
    updateKeyboardLift(false);
  }

  function resetSoftKbSentinel() {
    const el = softKeyboardRef.value;
    if (!el) return;
    el.value = ' ';
    try {
      el.setSelectionRange(1, 1);
    } catch (_) {}
  }

  function toggleSoftKeyboard(anchor = null) {
    const el = softKeyboardRef.value;
    if (!el) return;
    if (document.activeElement === el) {
      el.blur();
      stageRef.value?.focus();
      return;
    }
    const vvH = window.visualViewport?.height || window.innerHeight;
    if (!softKeyboardOpen.value) {
      baselineViewportHeight = Math.max(window.innerHeight, Math.round(vvH));
    }
    const hasValidAnchor = anchor && !(anchor instanceof Event) && Number.isFinite(anchor.y);
    keyboardAnchorY = hasValidAnchor ? anchor.y : lastTouchAnchorY;
    resetSoftKbSentinel();
    el.focus({ preventScroll: true });
  }

  function onSoftKbFocus() {
    softKeyboardOpen.value = true;
    softKbComposing = false;
    resetSoftKbSentinel();
    updateKeyboardLift(false);
  }

  function onSoftKbBlur() {
    softKeyboardOpen.value = false;
    softKbComposing = false;
    clearTimeout(kbFallbackTimer);
    keyboardLiftY.value = 0;
  }

  function onSoftKbCompositionStart() {
    softKbComposing = true;
  }

  function onSoftKbCompositionEnd(e) {
    softKbComposing = false;
    const inputHandler = getInputHandler?.();
    if (e.data && inputHandler) {
      inputHandler.sendText(e.data);
    }
    resetSoftKbSentinel();
  }

  function onSoftKbInput(e) {
    const inputHandler = getInputHandler?.();
    if (softKbComposing || e.isComposing || !inputHandler) return;
    const el = softKeyboardRef.value;
    const val = el ? el.value : '';
    if (e.inputType === 'deleteContentBackward' || val.length === 0) {
      inputHandler.sendKeyTap(0x08, 0);
      resetSoftKbSentinel();
      return;
    }
    if (e.inputType === 'insertLineBreak' || e.inputType === 'insertParagraph') {
      inputHandler.sendKeyTap(0x0d, 0);
      resetSoftKbSentinel();
      return;
    }
    const inserted = val.startsWith(' ') ? val.slice(1) : e.data || val;
    if (inserted) {
      inputHandler.sendText(inserted);
    }
    resetSoftKbSentinel();
  }

  function onSoftKbKeyDown(e) {
    const inputHandler = getInputHandler?.();
    if (softKbComposing || e.isComposing || !inputHandler) return;
    if (e.key === 'Enter') {
      e.preventDefault();
      inputHandler.sendKeyTap(0x0d, 0);
    } else if (e.key === 'Tab') {
      e.preventDefault();
      inputHandler.sendKeyTap(0x09, 0);
    } else if (e.key === 'Escape') {
      e.preventDefault();
      inputHandler.sendKeyTap(0x1b, 0);
      softKeyboardRef.value?.blur();
    }
  }

  function onVisualViewportChange() {
    const vv = typeof window !== 'undefined' ? window.visualViewport : null;
    const widthChanged = Math.abs(window.innerWidth - windowSize.width) > 40;
    if (widthChanged) {
      syncWindowMetrics();
      syncBaselineViewportHeight();
      clampHudPosition?.();
    } else if (!softKeyboardOpen.value && vv && vv.height > 0) {
      baselineViewportHeight = Math.max(window.innerHeight, Math.round(vv.height));
    }
    updateKeyboardLift(false);
  }

  function onResize() {
    if (softKeyboardOpen.value) {
      const widthChanged = Math.abs(window.innerWidth - windowSize.width) > 40;
      if (widthChanged) {
        syncWindowMetrics();
        syncBaselineViewportHeight();
        clampHudPosition?.();
      }
      updateKeyboardLift(false);
      return;
    }
    syncWindowMetrics();
    syncBaselineViewportHeight();
    clampHudPosition?.();
    if (isStreaming.value && form.dynamicResize && getSession?.() && !multiSessionResizeLocked.value) {
      clearTimeout(resizeTimer);
      resizeTimer = setTimeout(() => {
        maybeResizeForCurrentWindow({ force: false });
      }, 650);
    }
  }

  function onOrientationChange() {
    onResize();
    clearTimeout(orientationTimer);
    orientationTimer = setTimeout(() => {
      if (isUnmounted?.()) return;
      if (isStreaming.value && typeof window !== 'undefined') {
        window.scrollTo(0, 0);
      }
      onResize();
      if (isStreaming.value) {
        getSession?.()?.ensureVideoPlayback();
      }
    }, 220);
  }

  function resetViewportState() {
    clearResizeTimers();
    clearTouchRipples();
    softKeyboardOpen.value = false;
    softKeyboardRef.value?.blur();
    clearTimeout(kbFallbackTimer);
    clearTimeout(pinchResetTimer);
    finishViewportReset();
    keyboardLiftY.value = 0;
    viewport.scale = 1;
    viewport.panX = 0;
    viewport.panY = 0;
  }

  function disposeViewport() {
    detachStageGlobalListeners();
    resetViewportState();
    applyStreamingDocumentChrome(false);
  }

  return {
    windowSize,
    portraitSplitTopInsetPx,
    softKeyboardOpen,
    keyboardLiftY,
    isPinchingViewport,
    isViewportResetting,
    viewport,
    touchRipples,
    isPortraitSplitViewport,
    isPortraitSplitActive,
    windowResolution,
    effectiveVideoFitMode,
    videoStyle,
    isViewportTransformActive,
    viewportStyle,
    syncWindowMetrics,
    syncBaselineViewportHeight,
    measurePortraitSplitTopInset,
    maybeResizeForCurrentWindow,
    clearResizeTimers,
    handleViewportGesture,
    resetViewportZoom,
    onViewportTransitionEnd,
    setTouchAnchor,
    handleCustomKbAnchorUpdate,
    pushTouchRipple,
    clearTouchRipples,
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
    resetViewportState,
    disposeViewport,
  };
}
