import { createI18n } from 'vue-i18n';
import en from './locale/en.json';
import zh from './locale/zh.json';

function normalizeLocale(raw) {
  const value = String(raw || 'en').trim().replace('-', '_');
  if (!value) return 'en';
  if (value.toLowerCase().startsWith('zh')) return 'zh';
  return 'en';
}

export async function createPlayI18n() {
  let locale = normalizeLocale(typeof navigator !== 'undefined' ? navigator.language : 'en');
  try {
    const res = await fetch('/api/configLocale', {
      method: 'GET',
      credentials: 'same-origin',
      cache: 'no-store',
    });
    if (res.ok) {
      const data = await res.json();
      if (data?.locale) {
        locale = normalizeLocale(data.locale);
      }
    }
  } catch {
    // Fall back cleanly to browser language or English.
  }

  if (typeof document !== 'undefined' && document.documentElement) {
    document.documentElement.setAttribute('lang', locale);
  }

  return createI18n({
    legacy: false,
    globalInjection: true,
    locale,
    fallbackLocale: 'en',
    messages: { en, zh },
  });
}
