import assert from 'node:assert/strict';
import test from 'node:test';
import {
  PlayClipboardController,
  isEditableElement,
  isNativeClientPasteEvent,
  pngBlobSignature,
  pngBytesSignature,
  pngSignature,
} from '../../src_assets/common/play/src/play_clipboard.js';
import {
  CLIPBOARD_FILE_OFFER_MIME,
  CLIPBOARD_INLINE_THRESHOLD_BYTES,
  WebRtcStreamSession,
  buildClipboardFileDownloadUrl,
  parseClipboardFileOffer,
} from '../../src_assets/common/play/src/webrtc_session.js';

test('pure clipboard helpers detect editable elements, native paste chords, and PNG signatures', () => {
  assert.equal(isEditableElement({ tagName: 'INPUT' }), true);
  assert.equal(isEditableElement({ tagName: 'textarea' }), true);
  assert.equal(isEditableElement({ tagName: 'DIV', isContentEditable: true }), true);
  assert.equal(isEditableElement({ tagName: 'DIV', isContentEditable: false }), false);
  assert.equal(isEditableElement(null), false);

  assert.equal(isNativeClientPasteEvent({ metaKey: true, code: 'KeyV' }, true), true);
  assert.equal(isNativeClientPasteEvent({ ctrlKey: true, code: 'KeyV' }, true), false);
  assert.equal(isNativeClientPasteEvent({ ctrlKey: true, code: 'KeyV' }, false), true);
  assert.equal(isNativeClientPasteEvent({ shiftKey: true, code: 'Insert' }, false), true);

  const bytes = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3, 4]);
  const b64 = Buffer.from(bytes).toString('base64');
  assert.equal(pngSignature(''), '');
  assert.equal(pngBytesSignature(new Uint8Array()), '');
  const expectedSig = pngBytesSignature(bytes);
  assert.ok(expectedSig.startsWith(`png:${bytes.byteLength}:`));
  assert.equal(pngSignature(b64), expectedSig);
});

test('PlayClipboardController syncs local clipboard on granted paste shortcut and avoids duplicate sends', async () => {
  const sentTexts = [];
  const sentCombos = [];
  let releasedForPaste = 0;
  let releasedKeyboard = 0;

  const ctrl = new PlayClipboardController({
    isStreaming: () => true,
    isEnabled: () => true,
    isCustomButtonsEditing: () => false,
    getSession: () => ({
      sendClipboardText(text) {
        sentTexts.push(text);
        return true;
      },
      sendClipboardPng() {
        return true;
      },
    }),
    getInputHandler: () => ({
      markReleasedForPaste() {
        releasedForPaste += 1;
      },
      releaseKeyboardInputs() {
        releasedKeyboard += 1;
      },
      sendKeyCombo(modVks, keyVk, mask) {
        sentCombos.push({ modVks, keyVk, mask });
      },
    }),
    isMacClient: true,
    navigatorObj: {
      clipboard: {
        readText: async () => 'hello world',
      },
    },
    documentObj: {
      fullscreenElement: null,
      activeElement: { tagName: 'DIV' },
      hasFocus: () => true,
    },
    syncSettleDelayTextMs: 0,
  });

  ctrl.clipboardReadState = 'granted';
  let prevented = 0;
  let stopped = 0;
  const combo = { modifierVks: [0x5b], keyVk: 0x56, modifiersMask: 0x08 };

  const handled = ctrl.handlePasteShortcut(
    {
      repeat: false,
      metaKey: true,
      code: 'KeyV',
      preventDefault: () => {
        prevented += 1;
      },
      stopPropagation: () => {
        stopped += 1;
      },
    },
    combo
  );
  assert.equal(handled, true);
  assert.equal(prevented, 1);
  assert.equal(stopped, 1);
  assert.equal(releasedForPaste, 1);

  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(sentTexts, ['hello world']);
  assert.equal(releasedKeyboard, 1);
  assert.equal(sentCombos.length, 1);

  // Second paste with identical clipboard text skips redundant sendClipboardText but still triggers paste combo
  ctrl.handlePasteShortcut(
    { repeat: false, metaKey: true, code: 'KeyV', preventDefault() {}, stopPropagation() {} },
    combo
  );
  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(sentTexts, ['hello world']);
  assert.equal(sentCombos.length, 2);

  ctrl.destroy();
});

test('PlayClipboardController handles windowed native paste, copy/cut fallback synthesis, and incoming text flush', async () => {
  const sentTexts = [];
  const sentCombos = [];
  const writtenLocal = [];
  let recentCopyCut = false;

  const ctrl = new PlayClipboardController({
    isStreaming: () => true,
    isEnabled: () => true,
    isCustomButtonsEditing: () => false,
    getHostPlatform: () => 'windows',
    getSession: () => ({
      sendClipboardText(text) {
        sentTexts.push(text);
        return true;
      },
    }),
    getInputHandler: () => ({
      markReleasedForPaste() {},
      releaseKeyboardInputs() {},
      wasRecentCopyCut: () => recentCopyCut,
      sendKeyCombo(modVks, keyVk, mask) {
        sentCombos.push({ modVks, keyVk, mask });
      },
    }),
    isMacClient: false,
    navigatorObj: {
      clipboard: {
        writeText: async (text) => {
          writtenLocal.push(text);
        },
      },
    },
    documentObj: {
      fullscreenElement: null,
      activeElement: { tagName: 'DIV' },
      hasFocus: () => true,
    },
    pasteFallbackDelayMs: 30,
    syncSettleDelayTextMs: 0,
  });

  const combo = { modifierVks: [0xa2], keyVk: 0x56, modifiersMask: 0x02 };
  const armed = ctrl.handlePasteShortcut({ repeat: false, ctrlKey: true, code: 'KeyV' }, combo);
  assert.equal(armed, true);
  assert.ok(ctrl.pendingPaste);

  // Native paste event delivers text immediately and clears pending fallback
  let pastePrevented = false;
  ctrl.onWindowPaste({
    target: { tagName: 'DIV' },
    preventDefault: () => {
      pastePrevented = true;
    },
    clipboardData: {
      items: [],
      getData: (type) => (type === 'text/plain' ? 'from-native-paste' : ''),
    },
  });
  assert.equal(pastePrevented, true);
  assert.equal(ctrl.pendingPaste, null);

  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(sentTexts, ['from-native-paste']);
  assert.equal(sentCombos.length, 1);

  // Incoming remote text writes to local clipboard
  await ctrl.handleIncomingText('remote-copied');
  assert.deepEqual(writtenLocal, ['remote-copied']);
  assert.equal(ctrl.pendingRemoteClipboardText, null);

  // Browser-intercepted copy synthesizes Windows Ctrl+C when not recently sent
  ctrl.pendingRemoteClipboardText = 'deferred-copy';
  const copiedData = {};
  ctrl.onWindowCopy({
    target: { tagName: 'DIV' },
    preventDefault() {},
    clipboardData: {
      setData: (k, v) => {
        copiedData[k] = v;
      },
    },
  });
  assert.equal(copiedData['text/plain'], 'deferred-copy');
  assert.equal(ctrl.pendingRemoteClipboardText, null);
  assert.equal(sentCombos.length, 2);
  assert.equal(sentCombos[1].keyVk, 0x43); // 'C'

  // Recent copy/cut skips duplicate synthesis
  recentCopyCut = true;
  ctrl.onWindowCut({
    target: { tagName: 'DIV' },
    preventDefault() {},
  });
  assert.equal(sentCombos.length, 2);

  ctrl.destroy();
});

test('PlayClipboardController retries pending PNG on user gesture and coalesces compound text+PNG token', async () => {
  const prevClipboardItem = globalThis.ClipboardItem;
  class FakeClipboardItem {
    constructor(data) {
      this.data = data;
    }
  }
  globalThis.ClipboardItem = FakeClipboardItem;

  try {
    let allowWrite = false;
    const writtenItems = [];
    const ctrl = new PlayClipboardController({
      isStreaming: () => true,
      isEnabled: () => true,
      navigatorObj: {
        clipboard: {
          write: async (items) => {
            if (!allowWrite) throw new Error('Document not focused');
            writtenItems.push(items[0].data);
          },
          writeText: async () => {},
        },
      },
      compoundCoalesceMs: 30,
    });

    const pngBytes = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 1, 2, 3, 4]);
    const pngBlob = new Blob([pngBytes], { type: 'image/png' });
    const sig = await pngBlobSignature(pngBlob);
    assert.ok(sig.startsWith('png:8:'));
    assert.equal(sig, pngSignature(Buffer.from(pngBytes).toString('base64')));

    // Single PNG write fails while unfocused -> stays pending until pointerdown flush
    await ctrl.handleIncomingPngBlob(pngBlob, 0);
    assert.equal(writtenItems.length, 0);
    assert.equal(ctrl.hasPendingRemoteClipboard(), true);

    allowWrite = true;
    await ctrl.flushPendingRemoteClipboard();
    assert.equal(writtenItems.length, 1);
    assert.equal(writtenItems[0]['image/png'], pngBlob);
    assert.equal(ctrl.hasPendingRemoteClipboard(), false);

    // Compound token (text + PNG) coalesces into a single ClipboardItem write
    await ctrl.handleIncomingText('caption', 42);
    assert.equal(writtenItems.length, 1);
    await ctrl.handleIncomingPngBlob(pngBlob, 42);
    assert.equal(writtenItems.length, 2);
    assert.ok(writtenItems[1]['text/plain']);
    assert.equal(writtenItems[1]['image/png'], pngBlob);

    ctrl.destroy();
  } finally {
    globalThis.ClipboardItem = prevClipboardItem;
  }
});

test('WebRtcStreamSession offloads large clipboard payloads to HTTPS blob and parses file offers', async () => {
  const offerId = 'a'.repeat(64);
  const parsedV2 = parseClipboardFileOffer({
    version: 2,
    id: offerId,
    type: 'files',
    total_size: 120,
    expires_in: 1800,
    files: [
      { path: 'docs', size: 0, dir: true },
      { path: 'docs/report.pdf', size: 120, dir: false },
    ],
  });
  assert.ok(parsedV2);
  assert.equal(parsedV2.downloadableFiles.length, 1);
  assert.equal(parsedV2.downloadableFiles[0].index, 1);
  assert.equal(parsedV2.downloadableFiles[0].name, 'report.pdf');
  assert.equal(buildClipboardFileDownloadUrl(offerId, 1, false), `/api/webrtc/clipboard/file-transfer/${offerId}/1`);
  assert.equal(buildClipboardFileDownloadUrl(offerId, 0, true), `/api/webrtc/clipboard/file-transfer/${offerId}`);
  assert.equal(parseClipboardFileOffer({ id: 'bad-id', files: [] }), null);

  const prevFetch = globalThis.fetch;
  const sentControl = [];
  const fetchCalls = [];
  const receivedOffers = [];
  const receivedTexts = [];
  const receivedPngBlobs = [];

  globalThis.fetch = async (url, opts) => {
    fetchCalls.push({ url, method: opts?.method || 'GET', headers: opts?.headers });
    if (url === '/api/webrtc/clipboard/blob' && opts?.method === 'POST') {
      const size = opts.body?.byteLength ?? opts.body?.size ?? 0;
      return {
        ok: true,
        status: 200,
        async json() {
          return { id: 'blob-123', size, expires_in: 60 };
        },
      };
    }
    if (url === '/api/webrtc/clipboard/blob/ref-offer') {
      return {
        ok: true,
        status: 200,
        async json() {
          return {
            version: 2,
            id: offerId,
            type: 'files',
            files: [{ path: 'big.zip', size: 4096, dir: false }],
          };
        },
      };
    }
    if (url === '/api/webrtc/clipboard/blob/ref-text') {
      return {
        ok: true,
        status: 200,
        async text() {
          return 'large-remote-text';
        },
      };
    }
    if (url === '/api/webrtc/clipboard/blob/ref-png') {
      return {
        ok: true,
        status: 200,
        async blob() {
          return new Blob([new Uint8Array([0x89, 0x50, 0x4e, 0x47])], { type: 'image/png' });
        },
      };
    }
    throw new Error(`Unexpected fetch ${url}`);
  };

  try {
    const session = new WebRtcStreamSession({
      onClipboardText: (text, token) => receivedTexts.push({ text, token }),
      onClipboardPngBlob: (blob, token) => receivedPngBlobs.push({ size: blob.size, token }),
      onClipboardFileOffer: (offer) => receivedOffers.push(offer),
    });
    session.closed = false;
    session.clipboardBlobSupported = true;
    session.controlChannel = {
      readyState: 'open',
      bufferedAmount: 0,
      send(raw) {
        sentControl.push(JSON.parse(raw));
      },
    };

    const bigText = 'x'.repeat(CLIPBOARD_INLINE_THRESHOLD_BYTES + 128);
    const okText = await session.sendClipboardText(bigText);
    assert.equal(okText, true);
    assert.equal(sentControl.length, 1);
    assert.equal(sentControl[0].type, 'clipboard_ref');
    assert.equal(sentControl[0].id, 'blob-123');
    assert.equal(sentControl[0].mime, 'text/plain;charset=utf-8');

    const bigPng = new Blob([new Uint8Array(CLIPBOARD_INLINE_THRESHOLD_BYTES + 64)], { type: 'image/png' });
    const okPng = await session.sendClipboardPngBlob(bigPng);
    assert.equal(okPng, true);
    assert.equal(sentControl.length, 2);
    assert.equal(sentControl[1].type, 'clipboard_ref');
    assert.equal(sentControl[1].mime, 'image/png');

    session._handleControlMessage(
      JSON.stringify({ type: 'clipboard_ref', id: 'ref-text', mime: 'text/plain;charset=utf-8', size: 17, token: 9 })
    );
    session._handleControlMessage(
      JSON.stringify({ type: 'clipboard_ref', id: 'ref-png', mime: 'image/png', size: 4, token: 9 })
    );
    session._handleControlMessage(
      JSON.stringify({ type: 'clipboard_ref', id: 'ref-offer', mime: CLIPBOARD_FILE_OFFER_MIME, size: 120 })
    );
    await new Promise((r) => setTimeout(r, 20));

    assert.deepEqual(receivedTexts, [{ text: 'large-remote-text', token: 9 }]);
    assert.deepEqual(receivedPngBlobs, [{ size: 4, token: 9 }]);
    assert.equal(receivedOffers.length, 1);
    assert.equal(receivedOffers[0].id, offerId);
    assert.equal(fetchCalls.length, 5);
  } finally {
    globalThis.fetch = prevFetch;
  }
});

test('PlayClipboardController suppresses PNG echo consistently across inline base64 and Blob paths', async () => {
  const prevClipboardItem = globalThis.ClipboardItem;
  class FakeClipboardItem {
    constructor(data) {
      this.data = data;
    }
  }
  globalThis.ClipboardItem = FakeClipboardItem;

  try {
    const pngBytes = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 9, 8, 7, 6]);
    const pngBase64 = Buffer.from(pngBytes).toString('base64');
    const pngBlob = new Blob([pngBytes], { type: 'image/png' });
    const sentPngs = [];

    const ctrl = new PlayClipboardController({
      isStreaming: () => true,
      isEnabled: () => true,
      getSession: () => ({
        sendClipboardPng: (b64) => {
          sentPngs.push(b64);
          return true;
        },
        sendClipboardPngBlob: async (blob) => {
          sentPngs.push(blob);
          return true;
        },
      }),
      navigatorObj: {
        clipboard: {
          write: async () => {},
          read: async () => [{ types: ['image/png'], getType: async () => pngBlob }],
        },
      },
      documentObj: { hasFocus: () => true },
    });

    // Host sends inline base64 PNG; local clipboard read returns equivalent Blob -> must NOT echo back
    await ctrl.handleIncomingPng(pngBase64, 0);
    await ctrl.syncToHost(false);
    assert.equal(sentPngs.length, 0);
    // Explicit user sync still forces send when requested
    await ctrl.syncToHost(true);
    assert.equal(sentPngs.length, 1);
    ctrl.destroy();
  } finally {
    if (prevClipboardItem === undefined) delete globalThis.ClipboardItem;
    else globalThis.ClipboardItem = prevClipboardItem;
  }
});

test('host pasteboard acknowledgement controls paste, retries and disconnect', async () => {
  const session = new WebRtcStreamSession();
  session.clipboardAck = true;
  const messages = [];
  const notices = [];
  session.sendControlJson = (message) => { messages.push(message); return true; };
  let pastes = 0;
  const ctrl = new PlayClipboardController({
    isStreaming: () => true,
    isEnabled: () => true,
    getSession: () => session,
    getInputHandler: () => ({ releaseKeyboardInputs() {}, sendKeyCombo() { pastes++; } }),
    navigatorObj: { clipboard: { readText: async () => 'same text' } },
    onToast: (message) => notices.push(message),
  });
  const paste = () => ctrl.syncAndTriggerRemotePaste({ kind: 'text', text: 'same text' }, {}, ctrl.pasteToken);
  const acknowledge = (ok) => session._handleControlMessage(JSON.stringify({
    type: 'clipboard_ack', requestId: messages.at(-1).requestId, ok,
  }));

  const failed = paste();
  acknowledge(false);
  await failed;
  assert.equal(pastes, 0);
  const retry = paste();
  assert.equal(messages.length, 2);
  assert.equal(pastes, 0);
  acknowledge(true);
  await retry;
  await paste();
  assert.equal(pastes, 2);
  assert.equal(messages.length, 2);

  const pending = session.sendClipboardText('pending');
  await session.disconnect({ notifyServer: false });
  assert.equal(await pending, false);
  assert.equal(session._clipboardPending.size, 0);
  assert.deepEqual(notices, ['Clipboard sync failed']);
});

test('PlayClipboardController supports virtual smart paste, virtual copy, and bidirectional sync', async () => {
  const sentTexts = [];
  const writtenLocal = [];
  const sentCombos = [];
  const toasts = [];
  let hostPlatform = 'macos';
  let localText = 'local-snippet';
  let allowLocalRead = true;
  let allowLocalWrite = true;
  let syncEnabled = true;

  const ctrl = new PlayClipboardController({
    isStreaming: () => true,
    isEnabled: () => syncEnabled,
    getHostPlatform: () => hostPlatform,
    getSession: () => ({
      clipboardAck: true,
      sendClipboardText: async (text) => {
        sentTexts.push(text);
        return true;
      },
    }),
    getInputHandler: () => ({
      releaseKeyboardInputs() {},
      sendKeyCombo(modifierVks, keyVk, modifiersMask) {
        sentCombos.push({ modifierVks, keyVk, modifiersMask });
      },
    }),
    navigatorObj: {
      clipboard: {
        readText: async () => {
          if (!allowLocalRead) throw new Error('denied');
          return localText;
        },
        writeText: async (text) => {
          if (!allowLocalWrite) throw new Error('blocked');
          writtenLocal.push(text);
          localText = text;
        },
      },
    },
    documentObj: { hasFocus: () => true, activeElement: { tagName: 'BUTTON' } },
    onToast: (msg) => toasts.push(msg),
    syncSettleDelayTextMs: 0,
  });

  // 1. Virtual smart paste syncs local clipboard then sends macOS Cmd+V
  await ctrl.triggerVirtualPaste();
  assert.deepEqual(sentTexts, ['local-snippet']);
  assert.equal(sentCombos.length, 1);
  assert.deepEqual(sentCombos[0].modifierVks, [0x5b]);
  assert.equal(sentCombos[0].keyVk, 0x56);

  // 2. When local clipboard read fails, virtual smart paste still sends host paste combo (Windows Ctrl+V)
  hostPlatform = 'windows';
  allowLocalRead = false;
  await ctrl.triggerVirtualPaste();
  assert.equal(sentTexts.length, 1);
  assert.equal(sentCombos.length, 2);
  assert.deepEqual(sentCombos[1].modifierVks, [0xa2]);
  assert.equal(sentCombos[1].keyVk, 0x56);

  // 3. Pending remote clipboard: bidirectional sync flushes remote -> local first without clobbering host
  allowLocalRead = true;
  allowLocalWrite = false;
  await ctrl.handleIncomingText('remote-fresh');
  assert.equal(ctrl.hasPendingRemoteClipboard(), true);

  // If local write still fails, virtual paste must NOT push stale local text to host
  localText = 'stale-local';
  await ctrl.triggerVirtualPaste();
  assert.equal(sentTexts.length, 1);
  assert.equal(sentCombos.length, 3);

  // Once browser allows write inside gesture, syncBidirectional writes remote -> local and toasts
  allowLocalWrite = true;
  await ctrl.syncBidirectional(true);
  assert.deepEqual(writtenLocal, ['remote-fresh']);
  assert.equal(ctrl.hasPendingRemoteClipboard(), false);
  assert.equal(toasts.at(-1), 'Remote clipboard copied locally');

  // 4. With nothing pending from remote, syncBidirectional pushes local -> host
  localText = 'pushed-from-local';
  await ctrl.syncBidirectional(true);
  assert.deepEqual(sentTexts, ['local-snippet', 'pushed-from-local']);
  assert.equal(toasts.at(-1), 'Clipboard text synced');

  // 5. Virtual copy flushes pending remote text and sends host copy combo (Ctrl+C on Windows)
  ctrl.pendingRemoteClipboardText = 'queued-remote';
  await ctrl.triggerVirtualCopy();
  assert.equal(ctrl.hasPendingRemoteClipboard(), false);
  assert.equal(writtenLocal.at(-1), 'queued-remote');
  assert.equal(sentCombos.at(-1).keyVk, 0x43);
  assert.deepEqual(sentCombos.at(-1).modifierVks, [0xa2]);

  // 6. When clipboard sync is disabled, virtual paste still sends host paste combo cleanly
  syncEnabled = false;
  await ctrl.triggerVirtualPaste();
  assert.equal(sentCombos.length, 5);
  assert.equal(sentCombos.at(-1).keyVk, 0x56);

  ctrl.destroy();
});

test('legacy hosts skip settle delay when clipboard content is already cached', async () => {
  const session = new WebRtcStreamSession();
  session.clipboardAck = false;
  let sendCount = 0;
  let pastes = 0;
  session.sendControlJson = () => { sendCount++; return true; };
  const ctrl = new PlayClipboardController({
    isStreaming: () => true,
    isEnabled: () => true,
    getSession: () => session,
    getInputHandler: () => ({ releaseKeyboardInputs() {}, sendKeyCombo() { pastes++; } }),
    syncSettleDelayTextMs: 60,
  });

  const firstStart = Date.now();
  await ctrl.syncAndTriggerRemotePaste({ kind: 'text', text: 'cached text' }, {}, ctrl.pasteToken);
  const firstElapsed = Date.now() - firstStart;
  assert.equal(sendCount, 1);
  assert.equal(pastes, 1);
  assert.ok(firstElapsed >= 45, `expected settle delay on fresh send, got ${firstElapsed}ms`);

  const secondStart = Date.now();
  await ctrl.syncAndTriggerRemotePaste({ kind: 'text', text: 'cached text' }, {}, ctrl.pasteToken);
  const secondElapsed = Date.now() - secondStart;
  assert.equal(sendCount, 1);
  assert.equal(pastes, 2);
  assert.ok(secondElapsed < 30, `expected cache hit to skip settle delay, got ${secondElapsed}ms`);
});
