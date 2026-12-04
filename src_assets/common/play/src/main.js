import { createApp } from 'vue';
import './play_base.css';
import { installPlaySessionGuard } from './play_session_guard.js';
import { createPlayI18n } from './play_i18n.js';
import PlayApp from './PlayApp.vue';

async function bootstrap() {
  installPlaySessionGuard();
  const i18n = await createPlayI18n();
  const app = createApp(PlayApp);
  app.use(i18n);
  app.provide('i18n', i18n.global);
  app.mount('#app');
}

void bootstrap();
