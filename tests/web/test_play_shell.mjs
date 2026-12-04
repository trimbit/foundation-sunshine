import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

test('PlayNavbar uses root-relative links so /play/ never 444s', () => {
  const navbarPath = path.resolve(
    path.dirname(fileURLToPath(import.meta.url)),
    '../../src_assets/common/play/src/PlayNavbar.vue'
  );
  const src = fs.readFileSync(navbarPath, 'utf8');
  assert.equal(src.includes('href="./'), false, 'PlayNavbar must not contain relative ./ hrefs');
  for (const href of ['href="/"', 'href="/play"', 'href="/pin"', 'href="/apps"', 'href="/config"', 'href="/troubleshooting"']) {
    assert.ok(src.includes(href), `PlayNavbar missing ${href}`);
  }
});
