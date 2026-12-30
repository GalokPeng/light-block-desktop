import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { bindDownloads, defaultSource, setupUrl, setupName, fetchManifest } from '../site/public/downloads.mjs';

const version = 'v9.8.7';
const binary = Buffer.from('MZ verified test setup');
const digest = createHash('sha256').update(binary).digest('hex');
let counter = 0;

const feed = 'https://raw.githubusercontent.com/GalokPeng/light-block-desktop/updates/latest.json';
const api = 'https://api.github.com/repos/GalokPeng/light-block-desktop/releases/latest';
const manifest = { version, name: setupName, url: setupUrl('github', version), size: binary.length, sha256: digest };

async function apiTest(path, { method = 'GET', corrupt = false, feedData = manifest, apiSize = binary.length,
  apiBlocked = false, concurrent = false } = {}) {
  const requests = [];
  const methods = [];
  const original = globalThis.fetch;
  globalThis.fetch = async (input, options = {}) => {
    const url = String(input);
    requests.push(url);
    methods.push(options.method || 'GET');
    if (url === feed) {
      assert.equal(options.redirect, 'error');
      return feedData === null ? new Response(null, { status: 503 }) : Response.json(feedData);
    }
    if (url === api) {
      assert.equal(options.redirect, 'error');
      if (apiBlocked) return new Response('Rate limited', { status: 403 });
      return Response.json({ tag_name: version, draft: false, prerelease: false, assets: [{
        name: setupName, state: 'uploaded', size: apiSize, digest: 'sha256:' + digest, browser_download_url: manifest.url,
      }] });
    }
    if (url.endsWith('/' + setupName)) {
      return new Response(corrupt && url.startsWith('https://github.com/') ? 'broken' : binary);
    }
    throw new Error('Unexpected request ' + url);
  };
  try {
    const { default: handler } = await import('../api/setup.mjs?test=' + counter++);
    const request = endpoint => handler.fetch(new Request('https://example.test' + endpoint, { method }));
    const response = concurrent
      ? await Promise.all([request('/latest.json'), request('/download/?format=json')])
      : await request(path === '/latest.json' ? path : '/download/' + path);
    return { response, requests, methods };
  } finally { globalThis.fetch = original; }
}

test('language defaults and versioned URLs stay on known sources', () => {
  assert.equal(defaultSource('en'), 'github');
  assert.equal(defaultSource('zh-CN'), 'gh-proxy');
  assert.equal(defaultSource('zh-TW'), 'gh-proxy');
  assert.match(setupUrl('github'), /^https:\/\/github.com\/.+\/latest\/download\/Qingkuai-Setup-x64.exe$/);
  assert.match(setupUrl('ghfast', version), /^https:\/\/ghfast.top\/https:\/\/github.com\/.+\/v9.8.7\//);
  assert.throws(() => setupUrl('https://evil.test'));
  assert.throws(() => setupUrl('github', '../other'));
});

test('HTML defaults work with JavaScript disabled', async () => {
  const zh = await readFile(new URL('../site/public/index.html', import.meta.url), 'utf8');
  const en = await readFile(new URL('../site/public/en/index.html', import.meta.url), 'utf8');
  assert.equal([...zh.matchAll(/data-setup-download href="([^"]+)"/g)].length, 2);
  for (const [, url] of zh.matchAll(/data-setup-download href="([^"]+)"/g)) assert.equal(url, setupUrl('gh-proxy'));
  for (const [, url] of en.matchAll(/data-setup-download href="([^"]+)"/g)) assert.equal(url, setupUrl('github'));
  assert.match(zh, /value="gh-proxy" selected/);
  assert.match(en, /value="github" selected/);
});

test('switching sources updates every download link, with language-specific storage', async () => {
  const links = [{}, {}];
  const versionLabels = [{ textContent: '2.4.1 · MIT' }, { textContent: 'v2.4.1 is current.' }];
  const archive = {};
  const control = { addEventListener(_event, handler) { this.change = handler; } };
  const values = new Map();
  const storage = { getItem: key => values.get(key), setItem: (key, value) => values.set(key, value) };
  const doc = { documentElement: { lang: 'zh-CN' }, querySelectorAll: selector => selector === '[data-download-source]' ? [control] : selector === '[data-archive-download]' ? [archive] : selector === '[data-setup-download]' ? links : selector === '[data-setup-version]' ? versionLabels : [] };
  await bindDownloads(doc, storage, async () => ({ version, name: setupName, url: setupUrl('github', version) }));
  assert.equal(links[0].href, setupUrl('gh-proxy', version));
  assert.deepEqual(versionLabels.map(el => el.textContent), ['9.8.7 · MIT', 'v9.8.7 is current.']);
  control.value = 'ghfast';
  control.change();
  assert.ok(links.every(link => link.href === setupUrl('ghfast', version)));
  assert.equal(archive.href, setupUrl('ghfast', 'v1.0.0'));
  assert.equal(values.get('qingkuai-download-zh'), 'ghfast');
  doc.documentElement.lang = 'en';
  bindDownloads(doc, storage);
  assert.equal(links[0].href, setupUrl('github'));
});

test('offline metadata and blocked browser storage retain working default links', async () => {
  const link = {};
  const doc = { documentElement: { lang: 'en' }, querySelectorAll: selector => selector === '[data-setup-download]' ? [link] : [] };
  await bindDownloads(doc, { getItem() { throw Error('blocked'); } }, async () => { throw Error('offline'); });
  assert.equal(link.href, setupUrl('github'));
});

test('homepage asks for latest.json only and refuses installer redirects', async () => {
  const original = globalThis.fetch;
  const requests = [];
  globalThis.fetch = async (url, options) => {
    requests.push(url);
    assert.equal(options.redirect, 'error');
    return Response.json(manifest);
  };
  try {
    assert.deepEqual(await fetchManifest(), manifest);
    assert.deepEqual(requests, ['/latest.json']);
    const config = JSON.parse(await readFile(new URL('../vercel.json', import.meta.url), 'utf8'));
    assert.ok(config.rewrites.some(r => r.source === '/latest.json' && r.destination === '/api/setup?format=json'));
  } finally { globalThis.fetch = original; }
});

test('current and legacy checks never probe a release asset, even with HEAD', async () => {
  for (const path of ['/latest.json', '?format=json']) {
    const { response, requests, methods } = await apiTest(path, { apiBlocked: true });
    const { sources, ...body } = await response.json();
    assert.deepEqual(body, manifest);
    assert.equal(sources.length, 3);
    assert.equal(body.size, binary.length); // v2.0.0–2.0.3 need an integer here.
    assert.deepEqual(requests, [feed]);
    assert.deepEqual(methods, ['GET']);
  }
  const head = await apiTest('', { method: 'HEAD' });
  assert.equal(head.response.headers.get('X-Qingkuai-SHA256'), digest);
  assert.equal(await head.response.text(), '');
  assert.deepEqual(head.requests, [feed]);
  const both = await apiTest('', { concurrent: true });
  assert.deepEqual(await both.response[0].json(), await both.response[1].json());
  assert.deepEqual(both.requests, [feed]);
});

test('explicit language routes redirect to versioned sources without proxying Setup', async () => {
  for (const [query, source] of [['?lang=en', 'github'], ['?lang=zh', 'gh-proxy'], ['?lang=zh&source=ghfast', 'ghfast']]) {
    const { response, requests } = await apiTest(query);
    assert.equal(response.status, 302);
    assert.equal(response.headers.get('Location'), setupUrl(source, version));
    assert.deepEqual(requests, [feed]);
  }
});

test('broken manifests fall back only to GitHub JSON, never an asset URL', async () => {
  for (const bad of [null, { size: null }, { size: '40' }, { size: 2.5 }, { size: 128 * 1024 * 1024 + 1 },
    { name: 'other.exe' }, { url: 'https://foreign.example/setup.exe' }, { version: 'v2.4.2-rc' },
    { sha256: 'invalid' }, { padding: 'x'.repeat(65536) }]) {
    const { response, requests } = await apiTest('/latest.json', { feedData: bad && { ...manifest, ...bad } });
    assert.equal((await response.json()).sha256, digest);
    assert.deepEqual(requests, [feed, api]);
  }
  for (const options of [{ apiBlocked: true }, { apiSize: 0 }, { apiSize: null }, { apiSize: 2.5 }]) {
    const result = await apiTest('?format=json', { feedData: null, ...options });
    assert.equal(result.response.status, 503);
    assert.deepEqual(result.requests, [feed, api]);
  }
});

test('legacy downloads still verify the full file and reject a corrupt upstream', async () => {
  const { response, requests } = await apiTest('', { corrupt: true });
  assert.equal(response.status, 200);
  assert.deepEqual(Buffer.from(await response.arrayBuffer()), binary);
  assert.ok(requests.some(url => url.startsWith('https://gh-proxy.com/')));
});

test('unknown sources and formats are rejected and checksum text stays separate from Setup', async () => {
  assert.equal((await apiTest('?source=arbitrary')).response.status, 400);
  assert.equal((await apiTest('?format=arbitrary')).response.status, 400);
  const { response, requests } = await apiTest('?format=checksum');
  assert.deepEqual(requests, [feed]);
  assert.equal(await response.text(), `${digest}  ${setupName}\n`);
});
