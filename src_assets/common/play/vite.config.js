import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { defineConfig } from 'vite';
import vue from '@vitejs/plugin-vue';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const defaultOutDir = path.resolve(__dirname, '../../../build/assets/play');

export default defineConfig({
  root: __dirname,
  base: '/play/',
  plugins: [vue()],
  build: {
    outDir: process.env.PLAY_OUT_DIR || defaultOutDir,
    emptyOutDir: true,
    assetsDir: 'assets',
    sourcemap: false,
  },
});
