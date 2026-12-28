// Network first, so updates arrive; the cache keeps the app working offline.
const CACHE = 'ds-emu';
self.addEventListener('install', e => e.waitUntil(caches.open(CACHE).then(c => c.addAll(
  ['./', 'app.js', 'style.css', 'worker.js', 'audio.js', 'noods.js', 'noods.wasm', 'manifest.json', 'icon.png'].map(u => new Request(u, { cache: 'reload' })))).then(() => self.skipWaiting())));
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => {
  if (e.request.method !== 'GET' || new URL(e.request.url).origin !== location.origin) return;
  e.respondWith(fetch(e.request, { cache: 'no-cache' }).then(r => {
    if (r.ok) { const copy = r.clone(); caches.open(CACHE).then(c => c.put(e.request, copy)); }
    return r;
  }).catch(() => caches.match(e.request).then(r => r || caches.match(e.request, { ignoreSearch: true }))));
});
