/**
 * Shared HTTPS/CSRF fetch helpers for Mizar Web Play (/play).
 *
 * Preserves dual-platform compatibility with Windows Foundation Sunshine
 * (__Host-sunshine_csrf* cookies or injected provider) while staying a no-op
 * on hosts without CSRF tokens (e.g. macOS Mizar).
 */

const CSRF_HEADER = 'X-CSRF-Token';
const CSRF_COOKIE_PREFIX = '__Host-sunshine_csrf_';
const CSRF_COOKIE_DEFAULT = '__Host-sunshine_csrf';

let csrfHeadersProvider = null;

export function setCsrfHeadersProvider(provider) {
  csrfHeadersProvider = typeof provider === 'function' ? provider : null;
}

function safeDecodeCookieValue(raw) {
  try {
    return decodeURIComponent(raw);
  } catch {
    return raw;
  }
}

function readFallbackCsrfHeaders() {
  const cookieHeader = globalThis.document?.cookie;
  if (!cookieHeader) return {};

  const locationPort = globalThis.window?.location?.port;
  const p = locationPort ? Number(locationPort) : NaN;
  const portPrevName = Number.isInteger(p) && p > 1 ? `${CSRF_COOKIE_PREFIX}${p - 1}` : '';
  const portCurrName = Number.isInteger(p) && p > 1 ? `${CSRF_COOKIE_PREFIX}${p}` : '';

  let portCurrVal = '';
  let defaultVal = '';
  let anyPrefixVal = '';

  for (const rawPair of String(cookieHeader).split(';')) {
    const idx = rawPair.indexOf('=');
    if (idx <= 0) continue;
    const key = rawPair.slice(0, idx).trim();
    if (key !== CSRF_COOKIE_DEFAULT && !key.startsWith(CSRF_COOKIE_PREFIX)) continue;
    const value = safeDecodeCookieValue(rawPair.slice(idx + 1).trim());
    if (!value) continue;

    if (portPrevName && key === portPrevName) {
      return { [CSRF_HEADER]: value };
    }
    if (portCurrName && key === portCurrName && !portCurrVal) {
      portCurrVal = value;
    } else if (key === CSRF_COOKIE_DEFAULT && !defaultVal) {
      defaultVal = value;
    } else if (!anyPrefixVal) {
      anyPrefixVal = value;
    }
  }

  const chosen = portCurrVal || defaultVal || anyPrefixVal;
  return chosen ? { [CSRF_HEADER]: chosen } : {};
}

export function getCsrfHeaders() {
  if (csrfHeadersProvider) {
    try {
      const provided = csrfHeadersProvider();
      if (provided && typeof provided === 'object') {
        return { ...provided };
      }
    } catch {
      // Fall back to cookie extraction
    }
  }
  return readFallbackCsrfHeaders();
}

/**
 * @param {string} url
 * @param {unknown} bodyObj
 * @param {{ headers?: Record<string, string>, keepalive?: boolean, signal?: AbortSignal }} [options]
 */
export function postJson(url, bodyObj, { headers = {}, keepalive = false, signal = undefined } = {}) {
  /** @type {RequestInit} */
  const init = {
    method: 'POST',
    credentials: 'same-origin',
    headers: {
      'Content-Type': 'application/json',
      ...getCsrfHeaders(),
      ...headers,
    },
    body: JSON.stringify(bodyObj),
  };
  if (keepalive) init.keepalive = true;
  if (signal !== undefined) init.signal = signal;
  return fetch(url, init);
}
