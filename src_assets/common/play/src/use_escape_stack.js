import { onBeforeUnmount, watch } from 'vue';

const escapeStack = [];
let listenerAttached = false;

function handleWindowKeyDown(event) {
  if (event.key !== 'Escape' || event.isComposing || escapeStack.length === 0) return;
  for (let i = escapeStack.length - 1; i >= 0; i -= 1) {
    const entry = escapeStack[i];
    if (!entry) continue;
    const handled = entry.handler(event);
    if (handled !== false) {
      event.preventDefault();
      event.stopImmediatePropagation();
      return;
    }
  }
}

function syncListener() {
  if (typeof window === 'undefined') return;
  if (escapeStack.length > 0 && !listenerAttached) {
    window.addEventListener('keydown', handleWindowKeyDown, { capture: true });
    listenerAttached = true;
  } else if (escapeStack.length === 0 && listenerAttached) {
    window.removeEventListener('keydown', handleWindowKeyDown, { capture: true });
    listenerAttached = false;
  }
}

/**
 * Push a LIFO Escape handler onto the shared Web Play capture-phase stack.
 * Return `false` from handler to let the next stacked layer handle Escape.
 */
export function pushEscapeHandler(handler) {
  if (typeof handler !== 'function') return () => {};
  const entry = { handler };
  escapeStack.push(entry);
  syncListener();
  return () => {
    const idx = escapeStack.indexOf(entry);
    if (idx >= 0) {
      escapeStack.splice(idx, 1);
      syncListener();
    }
  };
}

/**
 * Reactive composable: keeps an Escape handler at the top of the LIFO stack
 * while `activeSource` evaluates truthy, cleaning up automatically on unmount.
 */
export function useEscapeKey(activeSource, onEscape) {
  let dispose = null;

  function detach() {
    if (dispose) {
      dispose();
      dispose = null;
    }
  }

  watch(
    activeSource,
    (active) => {
      detach();
      if (active) {
        dispose = pushEscapeHandler(onEscape);
      }
    },
    { immediate: true }
  );

  onBeforeUnmount(detach);

  return detach;
}
