// offline.py prepends a revision and the integrity hashes of the launcher only.
// The game data is never precached, intercepted or uploaded by this worker.
const prefix = 'kys-shell:' + self.registration.scope + ':';
const cacheName = prefix + revision;
// Static hosts can expose kyschess.html as the extensionless /kyschess.
const urls = new Map(Object.keys(shell).map(name =>
    [name === 'kyschess.html' ? self.registration.scope : new URL(name, self.location.href).href, name]));

self.addEventListener('install', event => {
    event.waitUntil((async () => {
        const cache = await caches.open(cacheName);
        await cache.addAll(Array.from(urls, ([url, name]) =>
            new Request(url, {
                cache: name.includes('?v=') ? 'force-cache' : 'no-cache',
                integrity: shell[name],
            })));
    })());
});

self.addEventListener('activate', event => {
    // Wait for pages using the previous build to close before changing engines.
    event.waitUntil((async () => {
        for (const key of await caches.keys()) {
            if (key.startsWith(prefix) && key !== cacheName) await caches.delete(key);
        }
        await self.clients.claim();
    })());
});

self.addEventListener('fetch', event => {
    if (event.request.method !== 'GET') return;
    const url = new URL(event.request.url);
    if (event.request.mode === 'navigate') url.search = '';
    if (!urls.has(url.href)) return;
    event.respondWith((async () => {
        // A new page requests its own versioned scripts. Never substitute a
        // previous release's scripts for a different build, even mid-update.
        if (event.request.mode === 'navigate' || event.request.cache === 'reload') {
            try {
                const fresh = await fetch(event.request, {
                    cache: event.request.cache === 'reload' ? 'reload' : 'no-cache',
                });
                if (fresh.ok || (event.request.mode === 'navigate' && fresh.type === 'opaqueredirect')) return fresh;
            } catch {
                // Keep the verified launcher usable without a connection.
            }
        }
        const response = await caches.match(url.href, {cacheName});
        return response || fetch(event.request);
    })());
});
