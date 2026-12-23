const SAFE_METHODS = new Set(['GET', 'HEAD', 'OPTIONS']);
const TOKEN_ANSWERS = /^\/api\/auth\/(session|login|setup|password)\/?$/;
const CSRF_HEADER = 'X-CSRF-Token';

let cachedCsrfCookieName = '';
let answeredCsrfToken = '';

function readCookieValue(cookieHeader, name) {
  if (!cookieHeader || !name) return '';
  const pairs = String(cookieHeader).split(';');
  for (const rawPair of pairs) {
    const idx = rawPair.indexOf('=');
    if (idx <= 0) continue;
    const key = rawPair.slice(0, idx).trim();
    if (key === name) {
      return decodeURIComponent(rawPair.slice(idx + 1).trim());
    }
  }
  return '';
}

export function readCsrfToken(cookieHeader = globalThis.document?.cookie, locationPort = globalThis.window?.location?.port) {
  if (cachedCsrfCookieName) {
    const exact = readCookieValue(cookieHeader, cachedCsrfCookieName);
    if (exact) return exact;
  }

  // Host uses __Host-sunshine_csrf for default port (47989 / Web UI 47990)
  // and __Host-sunshine_csrf_<service_port> for non-default ports.
  const candidates = [];
  if (locationPort) {
    const p = Number(locationPort);
    if (Number.isInteger(p) && p > 1) {
      candidates.push(`__Host-sunshine_csrf_${p - 1}`);
      candidates.push(`__Host-sunshine_csrf_${p}`);
    }
  }
  candidates.push('__Host-sunshine_csrf');

  for (const name of candidates) {
    const value = readCookieValue(cookieHeader, name);
    if (value) return value;
  }

  // Fallback scan for any __Host-sunshine_csrf* cookie on custom port mappings.
  if (cookieHeader) {
    for (const rawPair of String(cookieHeader).split(';')) {
      const idx = rawPair.indexOf('=');
      if (idx <= 0) continue;
      const key = rawPair.slice(0, idx).trim();
      if (key === '__Host-sunshine_csrf' || key.startsWith('__Host-sunshine_csrf_')) {
        return decodeURIComponent(rawPair.slice(idx + 1).trim());
      }
    }
  }

  return answeredCsrfToken;
}

export function csrfHeaders() {
  const token = readCsrfToken();
  return token ? { [CSRF_HEADER]: token } : {};
}

export function installPlaySessionGuard(win = globalThis.window) {
  if (!win || typeof win.fetch !== 'function' || win.__playSessionGuard) {
    return false;
  }

  const nativeFetch = win.fetch.bind(win);
  let leaving = false;

  win.fetch = async (input, init) => {
    const request = typeof input === 'object' && input !== null && 'url' in input ? input : null;
    let url;
    try {
      url = new URL(request ? request.url : String(input), win.location.href);
    } catch {
      return nativeFetch(input, init);
    }

    const ownApi = url.origin === win.location.origin && url.pathname.startsWith('/api/');
    let nextInit = init;
    if (ownApi) {
      const method = String(init?.method || request?.method || 'GET').toUpperCase();
      if (!SAFE_METHODS.has(method)) {
        const token = readCsrfToken(win.document?.cookie, win.location.port);
        if (token) {
          const headers = new Headers(init?.headers || request?.headers || {});
          if (!headers.has(CSRF_HEADER)) {
            headers.set(CSRF_HEADER, token);
          }
          nextInit = { ...init, headers };
        }
      }
    }

    const response = await nativeFetch(input, nextInit);
    if (ownApi && TOKEN_ANSWERS.test(url.pathname) && response.ok && typeof response.clone === 'function') {
      response
        .clone()
        .json()
        .then((body) => {
          if (typeof body?.csrf_cookie === 'string' && body.csrf_cookie) {
            cachedCsrfCookieName = body.csrf_cookie;
          }
          if (typeof body?.csrf_token === 'string' && body.csrf_token) {
            answeredCsrfToken = body.csrf_token;
          }
        })
        .catch(() => {});
    }

    if (
      ownApi &&
      response.status === 401 &&
      !url.pathname.startsWith('/api/auth/') &&
      win.location.pathname !== '/login' &&
      !leaving
    ) {
      leaving = true;
      const next = encodeURIComponent(`${win.location.pathname}${win.location.search}`);
      win.location.assign(`/login?next=${next}`);
    }

    return response;
  };

  win.__playSessionGuard = true;
  return true;
}
