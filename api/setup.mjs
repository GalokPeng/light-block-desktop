import { createHash } from 'node:crypto';
import { Readable } from 'node:stream';
import { downloadSources, setupUrl } from '../site/public/downloads.mjs';

const github = 'https://github.com';
const setupName = 'Qingkuai-Setup-x64.exe';
const officialOrigins = new Set([github, 'https://release-assets.githubusercontent.com', 'https://objects.githubusercontent.com']);
const mirrors = downloadSources.filter(source => source.id !== 'github').map(source => source.origin);
const maxInstallerBytes = 128 * 1024 * 1024;
const feed = 'https://raw.githubusercontent.com/GalokPeng/light-block-desktop/updates/latest.json';
let cachedRelease;
let pendingRelease;

async function fetchAsset(url, allowed, signal) {
  for (let redirect = 0; redirect < 5; redirect++) {
    if (!allowed.has(url.origin)) throw new Error('Unexpected asset host');
    const response = await fetch(url, { method: 'GET', redirect: 'manual', signal });
    if (![301, 302, 303, 307, 308].includes(response.status)) return response;
    await response.body?.cancel();
    url = new URL(response.headers.get('location'), url);
  }
  throw new Error('Too many asset redirects');
}

async function readBody(response, limit) {
  if (!response.ok || !response.body) {
    await response.body?.cancel();
    throw new Error('Asset unavailable');
  }
  const chunks = [];
  let size = 0;
  for await (const chunk of response.body) {
    size += chunk.byteLength;
    if (size > limit) throw new Error('Asset exceeds size limit');
    chunks.push(chunk);
  }
  return { chunks, size };
}

function validateManifest({ version, name, url, sha256, size }) {
  // The manifest can describe only this product's versioned stable installer.
  if (typeof version !== 'string' || !/^v\d{1,5}\.\d{1,5}\.\d{1,5}$/.test(version) ||
      name !== setupName || url !== setupUrl('github', version) ||
      typeof sha256 !== 'string' || !/^[0-9a-f]{64}$/.test(sha256) ||
      !Number.isSafeInteger(size) || size < 2 || size > maxInstallerBytes) {
    throw new Error('Invalid update manifest');
  }
  return { version, asset: new URL(url), sha256, size };
}

async function releaseFromManifest() {
  const response = await fetch(feed, { redirect: 'error', signal: AbortSignal.timeout(3000) });
  const { chunks } = await readBody(response, 64 * 1024);
  return validateManifest(JSON.parse(Buffer.concat(chunks).toString('utf8')));
}

// Emergency fallback for feed outages. Only query the GitHub metadata API.
// Never probe a release asset to determine a version, digest or file size.
async function releaseFromApi() {
  const url = 'https://api.github.com/repos/GalokPeng/light-block-desktop/releases/latest';
  const response = await fetch(url, { redirect: 'error', signal: AbortSignal.timeout(3500) });
  const { chunks } = await readBody(response, 256 * 1024);
  const release = JSON.parse(Buffer.concat(chunks).toString('utf-8'));
  const version = release.tag_name;
  if (release.draft || release.prerelease || typeof version !== 'string' || !/^v\d{1,5}\.\d{1,5}\.\d{1,5}$/.test(version)) {
    throw new Error('Release unavailable');
  }
  const installers = (release.assets || []).filter(asset => asset.name === setupName && asset.state === 'uploaded');
  const installer = installers.length === 1 ? installers[0] : null;
  const digest = /^sha256:([a-f0-9]{64})$/.exec(installer?.digest);
  return validateManifest({ version, name: installer?.name, url: installer?.browser_download_url,
    sha256: digest?.[1], size: installer?.size });
}

async function latestRelease() {
  if (cachedRelease?.until > Date.now()) return cachedRelease;
  if (!pendingRelease) {
    pendingRelease = releaseFromManifest().catch(releaseFromApi)
      .then(release => (cachedRelease = { ...release, until: Date.now() + 60_000 }))
      .finally(() => { pendingRelease = undefined; });
  }
  return pendingRelease;
}

async function verifiedSetup(release) {
  for (const origin of [github, ...mirrors]) {
    const official = origin === github;
    const url = official ? release.asset : new URL(origin + '/' + release.asset.href);
    const allowed = official ? officialOrigins : new Set([...officialOrigins, origin]);
    try {
      const response = await fetchAsset(url, allowed, AbortSignal.timeout(official ? 12000 : 20000));
      const file = await readBody(response, maxInstallerBytes);
      const hash = createHash('sha256');
      for (const chunk of file.chunks) hash.update(chunk);
      if (hash.digest('hex') === release.sha256) return file;
    } catch {
      // Try the next public source after an unavailable or interrupted download.
    }
  }
  throw new Error('No source returned the official Setup');
}

export default {
  async fetch(request) {
    if (request.method !== 'GET' && request.method !== 'HEAD') {
      return new Response(null, { status: 405, headers: { Allow: 'GET, HEAD' } });
    }
    try {
      const url = new URL(request.url);
      const format = url.pathname === '/latest.json' ? 'json' : url.searchParams.get('format');
      if (format && !['json', 'checksum'].includes(format)) return new Response('Unknown format', { status: 400 });
      const source = url.searchParams.get('source');
      const selected = source || (url.searchParams.get('lang') === 'zh' ? 'gh-proxy' : 'github');
      if (!downloadSources.some(item => item.id === selected)) return new Response('Unknown download source', { status: 400 });
      const release = await latestRelease();
      const headers = { 'X-Qingkuai-Version': release.version, 'X-Qingkuai-SHA256': release.sha256, 'Cache-Control': 'no-store' };
      if (request.method === 'HEAD') return new Response(null, { headers });
      if (!format && (source || url.searchParams.has('lang'))) {
        return new Response(null, { status: 302, headers: { ...headers, Location: setupUrl(selected, release.version) } });
      }
      if (format === 'json') {
        return Response.json({ version: release.version, name: setupName, sha256: release.sha256,
          size: release.size, url: release.asset.href,
          sources: downloadSources.map(source => ({ id: source.id, name: source.name, url: setupUrl(source.id, release.version) })),
        }, { headers });
      }
      if (format === 'checksum') {
        return new Response(`${release.sha256}  ${setupName}\n`, {
          headers: { ...headers, 'Content-Type': 'text/plain; charset=utf-8', 'X-Content-Type-Options': 'nosniff' },
        });
      }
      const { chunks, size } = await verifiedSetup(release);
      return new Response(Readable.toWeb(Readable.from(chunks)), {
        headers: {
          ...headers,
          'Content-Type': 'application/octet-stream',
          'Content-Disposition': 'attachment; filename="' + setupName + '"',
          'Content-Length': String(size),
          'X-Content-Type-Options': 'nosniff',
        },
      });
    } catch {
      return new Response('安装包暂不可用，请稍后重试。 Setup is temporarily unavailable. Please try again.', {
        status: 503,
        headers: { 'Content-Type': 'text/plain; charset=utf-8', 'Retry-After': '60', 'Cache-Control': 'no-store' },
      });
    }
  },
};
