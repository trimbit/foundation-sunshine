import { createApp, h } from 'vue';
import './play_base.css';
import { csrfHeaders, installPlaySessionGuard } from './play_session_guard.js';
import { createPlayI18n } from './play_i18n.js';
import { setCsrfHeadersProvider } from './webrtc_session.js';
import PlayApp from './PlayApp.vue';
import PlayNavbar from './PlayNavbar.vue';

async function bootstrap() {
  installPlaySessionGuard();
  setCsrfHeadersProvider(csrfHeaders);
  const i18n = await createPlayI18n();
  const app = createApp({
    name: 'PlayRoot',
    render() {
      return h(PlayApp, null, {
        navbar: () => h(PlayNavbar),
      });
    },
  });
  app.use(i18n);
  app.provide('i18n', i18n.global);
  app.mount('#app');
}

void bootstrap();
