import { getHostClipboardCombo } from './custom_buttons.js';

export function blobToBase64(blob) {
  return new Promise((resolve, reject) => {
    const reader = new FileReader();
    reader.onloadend = () => {
      const result = String(reader.result || '');
      const idx = result.indexOf(',');
      resolve(idx >= 0 ? result.slice(idx + 1) : result);
    };
    reader.onerror = reject;
    reader.readAsDataURL(blob);
  });
}

export function base64ToBlob(base64, mimeType = 'image/png') {
  const binary = atob(base64);
  const bytes = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i++) {
    bytes[i] = binary.charCodeAt(i);
  }
  return new Blob([bytes], { type: mimeType });
}

export function isEditableElement(el) {
  if (!el || !el.tagName) return false;
  const tag = el.tagName.toUpperCase();
  return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT' || Boolean(el.isContentEditable);
}

function bytesToHex(bytes) {
  let out = '';
  for (let i = 0; i < bytes.length; i += 1) {
    out += bytes[i].toString(16).padStart(2, '0');
  }
  return out;
}

export function pngBytesSignature(bytes) {
  if (!bytes || typeof bytes.byteLength !== 'number' || bytes.byteLength <= 0) return '';
  const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const head = view.subarray(0, Math.min(32, view.byteLength));
  const tailStart = Math.max(0, view.byteLength - 32);
  const tail = view.subarray(tailStart, view.byteLength);
  return `png:${view.byteLength}:${bytesToHex(head)}:${bytesToHex(tail)}`;
}

export function pngSignature(base64) {
  if (!base64 || typeof base64 !== 'string') return '';
  try {
    const binary = atob(base64);
    const bytes = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; i += 1) {
      bytes[i] = binary.charCodeAt(i);
    }
    return pngBytesSignature(bytes);
  } catch {
    return `b64:${base64.length}:${base64.slice(0, 32)}:${base64.slice(-32)}`;
  }
}

export async function pngBlobSignature(blob) {
  if (!blob || typeof blob.size !== 'number' || blob.size <= 0) return '';
  if (typeof blob.slice !== 'function' || typeof blob.arrayBuffer !== 'function') {
    return `png:${blob.size}`;
  }
  const head = new Uint8Array(await blob.slice(0, 32).arrayBuffer());
  const tailStart = Math.max(0, blob.size - 32);
  const tail = new Uint8Array(await blob.slice(tailStart, blob.size).arrayBuffer());
  return `png:${blob.size}:${bytesToHex(head)}:${bytesToHex(tail)}`;
}

export function isNativeClientPasteEvent(e, isMacClient) {
  if (!e) return false;
  if (isMacClient) {
    return Boolean(e.metaKey && !e.ctrlKey && !e.altKey && !e.shiftKey && e.code === 'KeyV');
  }
  return Boolean(
    (e.ctrlKey && !e.metaKey && !e.altKey && !e.shiftKey && e.code === 'KeyV') ||
      (e.shiftKey && !e.ctrlKey && !e.metaKey && !e.altKey && e.code === 'Insert')
  );
}

export class PlayClipboardController {
  /**
   * @param {{
   *   isStreaming?: () => boolean,
   *   isEnabled?: () => boolean,
   *   isCustomButtonsEditing?: () => boolean,
   *   getSession?: () => any,
   *   getInputHandler?: () => any,
   *   getHostPlatform?: () => string,
   *   onToast?: (msg: string, opts?: any) => void,
   *   isMacClient?: boolean,
   *   navigatorObj?: any,
   *   documentObj?: any,
   *   pasteFallbackDelayMs?: number,
   *   syncSettleDelayTextMs?: number,
   *   syncSettleDelayPngMs?: number,
   *   compoundCoalesceMs?: number,
   * }} [options]
   */
  constructor({
    isStreaming = undefined,
    isEnabled = undefined,
    isCustomButtonsEditing = undefined,
    getSession = undefined,
    getInputHandler = undefined,
    getHostPlatform = undefined,
    onToast = undefined,
    isMacClient = undefined,
    navigatorObj = undefined,
    documentObj = undefined,
    pasteFallbackDelayMs = 90,
    syncSettleDelayTextMs = 45,
    syncSettleDelayPngMs = 60,
    compoundCoalesceMs = 80,
  } = {}) {
    this._isStreaming = isStreaming || (() => false);
    this._isEnabled = isEnabled || (() => false);
    this._isCustomButtonsEditing = isCustomButtonsEditing || (() => false);
    this._getSession = getSession || (() => null);
    this._getInputHandler = getInputHandler || (() => null);
    this._getHostPlatform = getHostPlatform || (() => 'macos');
    this._onToast = onToast || (() => {});
    this._nav = navigatorObj;
    this._doc = documentObj;
    this._pasteFallbackDelayMs = pasteFallbackDelayMs;
    this._syncSettleDelayTextMs = syncSettleDelayTextMs;
    this._syncSettleDelayPngMs = syncSettleDelayPngMs;
    this._compoundCoalesceMs = compoundCoalesceMs;

    const nav = this._getNavigator();
    this.isMacClient =
      typeof isMacClient === 'boolean'
        ? isMacClient
        : Boolean(nav && /Mac|iPhone|iPad|iPod/i.test(nav.platform || nav.userAgent || ''));

    this.lastClipboardText = '';
    this.lastClipboardPngSig = '';
    this.pendingRemoteClipboardText = null;
    this.pendingRemoteClipboardPngBlob = null;
    this._compoundPending = null;
    this.clipboardReadState = 'unknown';
    this.clipboardPermissionStatus = null;
    this.pasteToken = 0;
    this.pendingPaste = null;
  }

  _getNavigator() {
    if (this._nav !== undefined) return this._nav;
    return typeof navigator !== 'undefined' ? navigator : null;
  }

  _getDocument() {
    if (this._doc !== undefined) return this._doc;
    return typeof document !== 'undefined' ? document : null;
  }

  shouldGuardStageEvent(target) {
    if (!this._isStreaming() || !this._getSession()) return false;
    if (this._isCustomButtonsEditing()) return false;
    const doc = this._getDocument();
    if (isEditableElement(target) || isEditableElement(doc?.activeElement)) return false;
    return true;
  }

  initPermissionMonitor() {
    const nav = this._getNavigator();
    if (!nav?.permissions?.query) return;
    nav.permissions
      .query({ name: 'clipboard-read' })
      .then((status) => {
        this.clipboardPermissionStatus = status;
        this.clipboardReadState = status.state || 'unknown';
        status.onchange = () => {
          this.clipboardReadState = status.state || 'unknown';
        };
      })
      .catch(() => {
        this.clipboardReadState = 'unknown';
      });
  }

  cancelPendingPaste() {
    this.pasteToken++;
    if (this.pendingPaste?.fallbackTimer) {
      clearTimeout(this.pendingPaste.fallbackTimer);
    }
    this.pendingPaste = null;
  }

  _clearCompoundPending() {
    if (this._compoundPending?.timer) {
      clearTimeout(this._compoundPending.timer);
    }
    this._compoundPending = null;
  }

  resetSessionState() {
    this.lastClipboardText = '';
    this.lastClipboardPngSig = '';
    this.cancelPendingPaste();
    this._clearCompoundPending();
    this.pendingRemoteClipboardText = null;
    this.pendingRemoteClipboardPngBlob = null;
  }

  destroy() {
    this.cancelPendingPaste();
    this._clearCompoundPending();
    if (this.clipboardPermissionStatus) {
      this.clipboardPermissionStatus.onchange = null;
      this.clipboardPermissionStatus = null;
    }
  }

  hasPendingRemoteClipboard() {
    return Boolean(this.pendingRemoteClipboardText || this.pendingRemoteClipboardPngBlob);
  }

  async _writeClipboardPayload({ text = null, pngBlob = null }) {
    const nav = this._getNavigator();
    if (!nav?.clipboard) return false;
    if (pngBlob && typeof ClipboardItem !== 'undefined' && nav.clipboard.write) {
      const itemData = { 'image/png': pngBlob };
      if (text && typeof Blob !== 'undefined') {
        itemData['text/plain'] = new Blob([text], { type: 'text/plain' });
      }
      await nav.clipboard.write([new ClipboardItem(itemData)]);
      return true;
    }
    if (text && nav.clipboard.writeText) {
      await nav.clipboard.writeText(text);
      return true;
    }
    return false;
  }

  async flushPendingRemoteClipboard() {
    if (!this.hasPendingRemoteClipboard() || !this._isEnabled()) {
      return;
    }
    const text = this.pendingRemoteClipboardText;
    const pngBlob = this.pendingRemoteClipboardPngBlob;
    try {
      const wrote = await this._writeClipboardPayload({ text, pngBlob });
      if (wrote) {
        if (this.pendingRemoteClipboardText === text) {
          this.pendingRemoteClipboardText = null;
        }
        if (this.pendingRemoteClipboardPngBlob === pngBlob) {
          this.pendingRemoteClipboardPngBlob = null;
        }
      }
    } catch (_) {
      // Keep pending remote clipboard payload for next user gesture or copy event
    }
  }

  async _commitRemoteClipboard({ text = null, pngBlob = null, pngSig = '' }) {
    if (!this._isEnabled()) return;
    this.lastClipboardText = text || '';
    this.lastClipboardPngSig = pngSig || '';
    this.pendingRemoteClipboardText = text || null;
    this.pendingRemoteClipboardPngBlob = pngBlob || null;
    try {
      const wrote = await this._writeClipboardPayload({ text, pngBlob });
      if (wrote) {
        if (this.pendingRemoteClipboardText === (text || null)) {
          this.pendingRemoteClipboardText = null;
        }
        if (this.pendingRemoteClipboardPngBlob === (pngBlob || null)) {
          this.pendingRemoteClipboardPngBlob = null;
        }
      }
    } catch (_) {
      // Browser may block async clipboard write when document lacks focus or gesture
    }
  }

  _enqueueCompoundFlavor(token, patch) {
    if (this._compoundPending && this._compoundPending.token !== token) {
      const prev = this._compoundPending;
      this._clearCompoundPending();
      void this._commitRemoteClipboard(prev);
    }
    if (!this._compoundPending) {
      this._compoundPending = {
        token,
        text: null,
        pngBlob: null,
        pngSig: '',
        timer: null,
      };
    }
    const pending = this._compoundPending;
    if (patch.text !== undefined) pending.text = patch.text;
    if (patch.pngBlob !== undefined) pending.pngBlob = patch.pngBlob;
    if (patch.pngSig !== undefined) pending.pngSig = patch.pngSig;

    if (pending.text && pending.pngBlob) {
      this._clearCompoundPending();
      return this._commitRemoteClipboard(pending);
    }
    if (pending.timer) {
      clearTimeout(pending.timer);
    }
    pending.timer = setTimeout(() => {
      if (this._compoundPending === pending) {
        this._compoundPending = null;
        void this._commitRemoteClipboard(pending);
      }
    }, this._compoundCoalesceMs);
    return Promise.resolve();
  }

  async handleIncomingText(text, token = 0) {
    if (!this._isEnabled()) return;
    if (token) {
      await this._enqueueCompoundFlavor(token, { text });
      return;
    }
    this._clearCompoundPending();
    await this._commitRemoteClipboard({ text, pngBlob: null, pngSig: '' });
  }

  async handleIncomingPng(base64, token = 0) {
    if (!this._isEnabled()) return;
    const pngSig = pngSignature(base64);
    const pngBlob = base64ToBlob(base64, 'image/png');
    if (token) {
      await this._enqueueCompoundFlavor(token, { pngBlob, pngSig });
      return;
    }
    this._clearCompoundPending();
    await this._commitRemoteClipboard({ text: null, pngBlob, pngSig });
  }

  async handleIncomingPngBlob(blob, token = 0) {
    if (!this._isEnabled() || !blob) return;
    const pngSig = await pngBlobSignature(blob);
    if (token) {
      await this._enqueueCompoundFlavor(token, { pngBlob: blob, pngSig });
      return;
    }
    this._clearCompoundPending();
    await this._commitRemoteClipboard({ text: null, pngBlob: blob, pngSig });
  }

  async readLocalPayload(includeImages = true) {
    const nav = this._getNavigator();
    if (includeImages && nav?.clipboard?.read) {
      try {
        const items = await nav.clipboard.read();
        for (const item of items) {
          if (item.types.includes('image/png')) {
            const blob = await item.getType('image/png');
            if (blob) {
              const sig = await pngBlobSignature(blob);
              return { kind: 'png', blob, sig };
            }
          }
          if (item.types.includes('text/plain')) {
            const blob = await item.getType('text/plain');
            const text = await blob.text();
            if (text) return { kind: 'text', text };
          }
        }
      } catch (_) {
        // Fall through to readText
      }
    }

    if (nav?.clipboard?.readText) {
      try {
        const text = await nav.clipboard.readText();
        if (text) return { kind: 'text', text };
      } catch (_) {
        // Clipboard read denied or unavailable
      }
    }

    return null;
  }

  sendRemotePasteCombo(combo) {
    const doc = this._getDocument();
    const session = this._getSession();
    const inputHandler = this._getInputHandler();
    if (
      !this._isStreaming() ||
      !session ||
      !inputHandler ||
      (doc && !doc.hasFocus()) ||
      isEditableElement(doc?.activeElement)
    ) {
      return;
    }
    inputHandler.releaseKeyboardInputs();
    inputHandler.sendKeyCombo(combo.modifierVks, combo.keyVk, combo.modifiersMask);
  }

  async _sendLocalPayload(session, payload, { force = false } = {}) {
    let pngSig = '';
    let text = '';
    let sent;
    if (payload.kind === 'png') {
      pngSig = payload.sig || (payload.base64 ? pngSignature(payload.base64) : await pngBlobSignature(payload.blob));
      if (!pngSig) return { ok: false, sent: false };
      if (!force && pngSig === this.lastClipboardPngSig) return { ok: true, sent: false };
      if (payload.blob && session.sendClipboardPngBlob) {
        sent = await session.sendClipboardPngBlob(payload.blob);
      } else {
        const base64 = payload.base64 || await blobToBase64(payload.blob);
        sent = await session.sendClipboardPng(base64);
      }
    } else {
      text = payload.text;
      if (!text) return { ok: false, sent: false };
      if (!force && text === this.lastClipboardText) return { ok: true, sent: false };
      sent = await session.sendClipboardText(text);
    }

    if (!sent || session.closed) return { ok: false, sent: false };
    this.lastClipboardText = text;
    this.lastClipboardPngSig = pngSig;
    this.pendingRemoteClipboardText = null;
    this.pendingRemoteClipboardPngBlob = null;
    return { ok: true, sent: true };
  }

  async syncAndTriggerRemotePaste(payload, combo, token) {
    const session = this._getSession();
    if (!session || token !== this.pasteToken || !this._isStreaming()) return;
    const doc = this._getDocument();
    if (doc && !doc.hasFocus()) return;

    if (payload) {
      const synced = await this._sendLocalPayload(session, payload).catch(() => ({ ok: false, sent: false }));
      if (token !== this.pasteToken) return;
      if (!synced.ok) {
        this._onToast('Clipboard sync failed');
        return;
      }
      // Legacy hosts do not acknowledge pasteboard writes; only settle when new content was sent.
      if (synced.sent && !session.clipboardAck) {
        const delay = payload.kind === 'png' ? this._syncSettleDelayPngMs : this._syncSettleDelayTextMs;
        if (delay > 0) await new Promise((resolve) => setTimeout(resolve, delay));
      }
    }
    if (token === this.pasteToken) this.sendRemotePasteCombo(combo);
  }

  handlePasteShortcut(e, combo) {
    const session = this._getSession();
    if (!this._isStreaming() || !session || !this._isEnabled()) {
      return false;
    }
    if (e.repeat) {
      e.preventDefault();
      e.stopPropagation();
      return true;
    }

    const nav = this._getNavigator();
    const doc = this._getDocument();
    const inputHandler = this._getInputHandler();

    // Case 1: Clipboard read already granted — sync without browser popup and send paste combo
    if (
      this.clipboardReadState === 'granted' &&
      (nav?.clipboard?.read || nav?.clipboard?.readText)
    ) {
      this.cancelPendingPaste();
      const token = ++this.pasteToken;
      inputHandler?.markReleasedForPaste();
      e.preventDefault();
      e.stopPropagation();
      this.readLocalPayload(true)
        .then((payload) => this.syncAndTriggerRemotePaste(payload, combo, token))
        .catch(() => {
          if (token === this.pasteToken) this._onToast('Clipboard sync failed');
        });
      return true;
    }

    // Case 2: Windowed mode without pre-granted Clipboard API permission —
    // allow the trusted native browser 'paste' event to deliver clipboardData without prompts.
    if (!doc?.fullscreenElement && isNativeClientPasteEvent(e, this.isMacClient)) {
      this.cancelPendingPaste();
      const token = ++this.pasteToken;
      inputHandler?.markReleasedForPaste();
      const fallbackTimer = setTimeout(() => {
        if (this.pendingPaste && this.pendingPaste.token === token) {
          this.pendingPaste = null;
          this.sendRemotePasteCombo(combo);
        }
      }, this._pasteFallbackDelayMs);
      this.pendingPaste = { token, combo, fallbackTimer };
      return true;
    }

    // Case 3: Fullscreen keyboard lock (no native paste event) or non-native paste chord —
    // forward keydown normally so existing shortcut behavior is preserved.
    return false;
  }

  async syncToHost(explicit = false) {
    const session = this._getSession();
    if (!session || !this._isEnabled()) return;
    const nav = this._getNavigator();
    if (!nav?.clipboard?.read && !nav?.clipboard?.readText) return;

    const payload = await this.readLocalPayload(explicit);
    if (!payload) {
      if (explicit && nav?.clipboard?.readText) {
        try {
          await nav.clipboard.readText();
        } catch (_) {
          this._onToast('Clipboard read denied by browser');
        }
      }
      return;
    }

    const synced = await this._sendLocalPayload(session, payload, { force: explicit }).catch(() => ({ ok: false, sent: false }));
    if (explicit && !session.closed) {
      if (!synced.ok) this._onToast('Clipboard sync failed');
      else this._onToast(payload.kind === 'png' ? 'Clipboard image synced' : 'Clipboard text synced');
    }
  }

  async syncBidirectional(explicit = true) {
    if (!this._isStreaming() || !this._getSession() || !this._isEnabled()) return;
    if (this.hasPendingRemoteClipboard()) {
      const hadText = Boolean(this.pendingRemoteClipboardText);
      await this.flushPendingRemoteClipboard();
      if (!this.hasPendingRemoteClipboard()) {
        if (explicit) {
          this._onToast(hadText ? 'Remote clipboard copied locally' : 'Remote image copied locally');
        }
        return;
      }
    }
    await this.syncToHost(explicit);
  }

  async triggerVirtualPaste() {
    const session = this._getSession();
    if (!this._isStreaming() || !session) return;
    const combo = getHostClipboardCombo('paste', this._getHostPlatform() || 'macos');
    this.cancelPendingPaste();
    const token = ++this.pasteToken;

    if (!this._isEnabled()) {
      this.sendRemotePasteCombo(combo);
      return;
    }

    if (this.hasPendingRemoteClipboard()) {
      await this.flushPendingRemoteClipboard();
      if (token !== this.pasteToken || !this._isStreaming()) return;
      if (this.hasPendingRemoteClipboard()) {
        // Remote clipboard has not synced down locally yet; avoid clobbering host with stale local text.
        this.sendRemotePasteCombo(combo);
        return;
      }
    }

    let payload = null;
    try {
      payload = await this.readLocalPayload(true);
    } catch (_) {
      payload = null;
    }
    if (token !== this.pasteToken || !this._isStreaming()) return;

    if (payload) {
      await this.syncAndTriggerRemotePaste(payload, combo, token);
      return;
    }
    this.sendRemotePasteCombo(combo);
  }

  async triggerVirtualCopy() {
    const session = this._getSession();
    const inputHandler = this._getInputHandler();
    if (!this._isStreaming() || !session || !inputHandler) return;

    if (this.hasPendingRemoteClipboard()) {
      await this.flushPendingRemoteClipboard();
    }
    const combo = getHostClipboardCombo('copy', this._getHostPlatform() || 'macos');
    inputHandler.releaseKeyboardInputs();
    inputHandler.sendKeyCombo(combo.modifierVks, combo.keyVk, combo.modifiersMask);
  }

  onWindowPaste(e) {
    if (!this.shouldGuardStageEvent(e.target)) return;
    e.preventDefault();

    const activePending = this.pendingPaste;
    this.pendingPaste = null;
    if (activePending?.fallbackTimer) {
      clearTimeout(activePending.fallbackTimer);
    }

    const combo = activePending?.combo || getHostClipboardCombo('paste', this._getHostPlatform() || 'macos');
    const token = activePending ? activePending.token : ++this.pasteToken;

    if (!this._isEnabled()) {
      this.sendRemotePasteCombo(combo);
      return;
    }

    // Extract clipboardData synchronously before the paste event finishes
    const dt = e.clipboardData;
    let pngBlob = null;
    if (dt?.items) {
      for (const item of dt.items) {
        if (item.type === 'image/png') {
          pngBlob = item.getAsFile();
          if (pngBlob) break;
        }
      }
    }
    const text = dt ? dt.getData('text/plain') : '';

    if (pngBlob) {
      pngBlobSignature(pngBlob)
        .then((sig) => this.syncAndTriggerRemotePaste({ kind: 'png', blob: pngBlob, sig }, combo, token))
        .catch(() => {
          if (token === this.pasteToken) this._onToast('Clipboard sync failed');
        });
      return;
    }

    void this.syncAndTriggerRemotePaste(text ? { kind: 'text', text } : null, combo, token);
  }

  onWindowCopy(e) {
    if (!this.shouldGuardStageEvent(e.target)) return;
    e.preventDefault();

    if (this.pendingRemoteClipboardText && e.clipboardData?.setData) {
      try {
        e.clipboardData.setData('text/plain', this.pendingRemoteClipboardText);
        this.pendingRemoteClipboardText = null;
      } catch (_) {}
    }

    const inputHandler = this._getInputHandler();
    // If the browser intercepted Cmd/Ctrl+C or Edit -> Copy before keydown reached the stage,
    // synthesize the host platform copy shortcut (Ctrl+C on Windows/Linux, Cmd+C on macOS).
    if (inputHandler && !inputHandler.wasRecentCopyCut(160)) {
      const copyCombo = getHostClipboardCombo('copy', this._getHostPlatform() || 'macos');
      inputHandler.sendKeyCombo(copyCombo.modifierVks, copyCombo.keyVk, copyCombo.modifiersMask);
    }
  }

  onWindowCut(e) {
    if (!this.shouldGuardStageEvent(e.target)) return;
    e.preventDefault();

    const inputHandler = this._getInputHandler();
    if (inputHandler && !inputHandler.wasRecentCopyCut(160)) {
      const cutCombo = getHostClipboardCombo('cut', this._getHostPlatform() || 'macos');
      inputHandler.sendKeyCombo(cutCombo.modifierVks, cutCombo.keyVk, cutCombo.modifiersMask);
    }
  }

  onWindowPointerDown() {
    if (this._isStreaming() && this.hasPendingRemoteClipboard()) {
      this.flushPendingRemoteClipboard();
    }
  }

  onFocusSync() {
    if (!this._isStreaming() || !this._isEnabled()) return;
    if (this.hasPendingRemoteClipboard()) {
      this.flushPendingRemoteClipboard();
    } else if (this.clipboardReadState === 'granted') {
      this.syncToHost(false);
    }
  }
}
