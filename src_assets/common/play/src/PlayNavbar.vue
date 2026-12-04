<template>
  <nav class="play-navbar">
    <div class="play-navbar-inner">
      <a class="play-navbar-brand" href="/" title="Sunshine">
        <img :src="'/images/logo-sunshine-256.png'" height="32" width="32" alt="Sunshine" />
        <span class="play-navbar-brand-text">Sunshine</span>
      </a>
      <button
        type="button"
        class="play-navbar-toggle"
        :aria-expanded="String(menuOpen)"
        aria-label="Toggle navigation"
        @click="menuOpen = !menuOpen"
      >
        ☰
      </button>
      <div class="play-navbar-links" :class="{ open: menuOpen }">
        <a class="play-nav-link" href="/"><Home :size="16" /> {{ $t('navbar.home') }}</a>
        <a class="play-nav-link active" href="/play"><MonitorPlay :size="16" /> {{ $t('navbar.play') }}</a>
        <a class="play-nav-link" href="/pin"><Lock :size="16" /> {{ $t('navbar.pin') }}</a>
        <a class="play-nav-link" href="/apps"><Layers :size="16" /> {{ $t('navbar.applications') }}</a>
        <a class="play-nav-link" href="/config"><Settings :size="16" /> {{ $t('navbar.configuration') }}</a>
        <a class="play-nav-link" href="/troubleshooting"><Info :size="16" /> {{ $t('navbar.troubleshoot') }}</a>
        <button
          type="button"
          class="play-nav-theme-btn"
          :title="$t('navbar.toggle_theme')"
          @click="cycleTheme"
        >
          {{ themeLabel }}
        </button>
      </div>
    </div>
  </nav>
</template>

<script setup>
import { computed, onMounted, ref } from 'vue';
import { Home, Info, Layers, Lock, MonitorPlay, Settings } from 'lucide-vue-next';

const THEME_STORAGE_KEY = 'lumen.play.theme';
const themeMode = ref('dark');
const menuOpen = ref(false);

const themeLabel = computed(() => {
  if (themeMode.value === 'light') return '☀ Light';
  return '☾ Dark';
});

function applyTheme(mode) {
  themeMode.value = mode === 'light' ? 'light' : 'dark';
  if (typeof document !== 'undefined' && document.documentElement) {
    document.documentElement.setAttribute('data-bs-theme', themeMode.value);
  }
}

function cycleTheme() {
  const next = themeMode.value === 'dark' ? 'light' : 'dark';
  applyTheme(next);
  try {
    localStorage.setItem(THEME_STORAGE_KEY, next);
  } catch {
    // ignore storage failures
  }
}

onMounted(() => {
  let saved = 'dark';
  try {
    saved = localStorage.getItem(THEME_STORAGE_KEY) || 'dark';
  } catch {
    saved = 'dark';
  }
  applyTheme(saved);
});
</script>
