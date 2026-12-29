function trackResponseBytes(stream, onProgress, onComplete) {
    let received = 0;
    onProgress?.(received);
    return stream.pipeThrough(new TransformStream({
        transform(chunk, controller) {
            received += chunk.byteLength;
            onProgress?.(received);
            controller.enqueue(chunk);
        },
        flush() {
            onComplete?.();
        },
    }));
}

async function loadGzipWasm(url, imports, {onProgress, onDownloadComplete, fetchAsset = fetch, verifyWasm} = {}) {
    const response = await fetchAsset(url);
    if (!response.ok) {
        throw new Error('HTTP ' + response.status + ' for ' + url);
    }
    const copy = verifyWasm && response.clone();
    let body = response.body;
    if (onProgress || onDownloadComplete) {
        const length = Number(response.headers.get('Content-Length'));
        const encoding = response.headers.get('Content-Encoding');
        const total = (!encoding || encoding === 'identity') && Number.isSafeInteger(length) && length > 0
            ? length : null;
        body = trackResponseBytes(body, received => onProgress?.(received, total), onDownloadComplete);
    }
    const stream = body.pipeThrough(new DecompressionStream('gzip'));
    const wasm = new Response(stream, {
        headers: { 'Content-Type': 'application/wasm' }
    });
    if (!verifyWasm) return WebAssembly.instantiateStreaming(wasm, imports);
    // A static host may serve a different binary at the old query URL during
    // deployment. Do not run even a valid module until its bytes match.
    const [module] = await Promise.all([WebAssembly.compileStreaming(wasm), verifyWasm(url, copy)]);
    return {module, instance: await WebAssembly.instantiate(module, imports)};
}

// Pin each game file to the content listed in this release's manifest.
function createManifestFetch(manifest, fetchAsset = fetch) {
    const hashes = new Map(manifest.files.map((path, i) => ['kys' + path, manifest.hashes[i]]));
    return (url, options) => {
        const hash = hashes.get(url);
        if (!hash) return fetchAsset(url, options);
        return fetchAsset(url + '?v=' + encodeURIComponent(hash), {
            ...options,
            cache: options?.cache === 'reload' ? 'reload' : 'force-cache',
            integrity: 'sha256-' + hash,
        });
    };
}

// Share background UI requests with synchronous file opens. A pending request
// never marks its empty manifest entry as usable file data.
function createLazyAssetLoader(FS, fetchAsset = fetch, progressForAsset) {
    const textureGroups = new Map();
    const foreground = new Map();
    const maxTextureRequests = 12;
    const prefetchQueue = new Set();
    const currentTargets = new Set();
    const reservations = new Map();
    const memory = globalThis.navigator?.deviceMemory;
    const constrained = memory <= 2 || globalThis.navigator?.connection?.saveData;
    const battleRequests = constrained ? 6 : memory >= 8 ? 12 : 8;
    const battleMiB = constrained ? 8 : memory >= 8 ? 24 : 16;
    let confirmed = false;
    let prefetchBytes = 0;
    let prefetchRequests = 0;
    let prefetchScheduled = false;
    let nextPrefetchId = 0;
    let activePrefetchId = 0;

    function normalizePath(path) {
        return path.replace(/\/+/g, '/').replace(/\/$/, '');
    }

    function find(path) {
        try { return FS.lookupPath(path, {follow: true}).node; }
        catch (_) { return null; }
    }

    function releaseReservation(node) {
        const bytes = reservations.get(node);
        if (bytes === undefined) return;
        prefetchBytes -= bytes;
        reservations.delete(node);
        schedulePrefetch();
    }

    async function readReserved(response, node, capacity, pending) {
        let bytes = new Uint8Array(capacity);
        const reader = response.body.getReader();
        let offset = 0;
        try {
            for (;;) {
                const {done, value} = await reader.read();
                if (node._loadPromise !== pending) {
                    await reader.cancel();
                    return new Uint8Array(0);
                }
                if (done) return offset === bytes.byteLength ? bytes : bytes.slice(0, offset);
                if (value.byteLength > bytes.byteLength - offset) {
                    if (reservations.has(node)) {
                        // Let required loading start a fresh request while this stream closes.
                        delete node._loadPromise;
                        releaseReservation(node);
                        await reader.cancel();
                        throw new Error('Asset exceeds its declared prefetch size');
                    }
                    const grown = new Uint8Array(Math.max(bytes.byteLength * 2, offset + value.byteLength));
                    grown.set(bytes);
                    bytes = grown;
                }
                bytes.set(value, offset);
                offset += value.byteLength;
            }
        } finally {
            reader.releaseLock();
        }
    }

    // Only retry transient transport failures, before any bytes reach the filesystem.
    async function fetchResponse(url, speculative) {
        const options = {cache: 'no-cache', priority: speculative ? 'low' : 'auto'};
        if (speculative) return fetchAsset(url, options);
        try {
            const response = await fetchAsset(url, options);
            if (![408, 502, 503, 504].includes(response.status)) return response;
            await response.body?.cancel();
        } catch (error) {
            if (error.name !== 'TypeError') throw error;
        }
        return fetchAsset(url, {...options, cache: 'reload'});
    }

    function download(node, capacity) {
        const speculative = capacity !== undefined;
        const pending = fetchResponse(node._lazyUrl, speculative)
            .then(async response => {
                if (node._loadPromise !== pending) return;
                if (!response.ok) throw new Error('HTTP ' + response.status + ' for ' + node._lazyUrl);
                const progress = speculative ? undefined : progressForAsset?.(node);
                const readable = progress && response.body
                    ? new Response(trackResponseBytes(response.body, progress.onProgress)) : response;
                const bytes = (speculative && reservations.has(node))
                    ? await readReserved(response, node, capacity, pending)
                    : new Uint8Array(await readable.arrayBuffer());
                if (node._loadPromise !== pending) return;
                const reserved = reservations.get(node);
                if (reserved !== undefined && reserved !== bytes.byteLength) {
                    prefetchBytes -= reserved - bytes.byteLength;
                    reservations.set(node, bytes.byteLength);
                }
                node.contents = bytes;
                node.usedBytes = bytes.byteLength;
                node._loaded = true;
                progress?.onComplete();
            }).catch(error => {
                if (node._loadPromise !== pending) throw error;
                if (speculative && !foreground.has(node)) {
                    // A request made only for prefetch can fail and still be fetched normally later.
                    delete node._loadPromise;
                    releaseReservation(node);
                } else {
                    node._loadError = error;
                }
                throw error;
            });
        node._loadPromise = pending;
        return pending;
    }

    function load(node) {
        releaseReservation(node);
        if (node._loaded) return Promise.resolve();
        const pending = node._loadPromise ?? download(node);
        if (foreground.get(node) !== pending) {
            foreground.set(node, pending);
            const done = () => {
                if (foreground.get(node) === pending) {
                    foreground.delete(node);
                    schedulePrefetch();
                }
            };
            pending.then(done, done);
        }
        return pending;
    }

    // A reroll can leave the allowance occupied by the previous enemy team.
    // Reclaim only completed, unused data outside the current target set.
    // A foreground read releases its reservation before accessing the bytes.
    function reserveSpace(bytes, budget) {
        let needed = prefetchBytes + bytes - budget;
        if (needed <= 0) return true;
        const unused = [];
        for (const [node, size] of reservations) {
            if (!node._loaded || currentTargets.has(node)) continue;
            unused.push(node);
            needed -= size;
            if (needed <= 0) {
                for (const old of unused) invalidateNode(old);
                return true;
            }
        }
        return false;
    }

    function schedulePrefetch() {
        if (prefetchScheduled || prefetchQueue.size === 0) return;
        prefetchScheduled = true;
        setTimeout(() => {
            prefetchScheduled = false;
            // Before map selection, speculative traffic yields to the UI. Once the
            // encounter is confirmed, keep the required queue moving during a miss.
            if (!confirmed && foreground.size !== 0) return;
            const limit = confirmed ? battleRequests : 2;
            const budget = (confirmed ? battleMiB : 8) * 1024 * 1024;
            for (const node of prefetchQueue) {
                if (prefetchRequests >= limit) break;
                const bytes = node._lazySize;
                if (node._loaded || node._loadPromise || !Number.isSafeInteger(bytes) || bytes <= 0 || bytes > budget) {
                    prefetchQueue.delete(node);
                    continue;
                }
                if (!reserveSpace(bytes, budget)) continue;
                prefetchQueue.delete(node);
                reservations.set(node, bytes);
                prefetchBytes += bytes;
                ++prefetchRequests;
                const done = () => {
                    --prefetchRequests;
                    schedulePrefetch();
                };
                download(node, bytes).then(done, done);
            }
        }, 0);
    }

    function beginPrefetch() {
        prefetchQueue.clear();
        currentTargets.clear();
        confirmed = false;
        activePrefetchId = ++nextPrefetchId;
        return activePrefetchId;
    }

    function confirmPrefetch(id) {
        if (!id || id !== activePrefetchId) return;
        confirmed = true;
        schedulePrefetch();
    }

    function endPrefetch(id) {
        if (id !== activePrefetchId) return;
        prefetchQueue.clear();
        currentTargets.clear();
        confirmed = false;
        activePrefetchId = 0;
    }

    function prepareNode(node, limit = Infinity) {
        if (!node) return 2;
        if (!node._lazyUrl || node._loaded) {
            releaseReservation(node);
            return 1;
        }
        if (node._loadError) return -1;
        // Poll again next frame without attaching another promise handler.
        // An in-flight prefetch can still be promoted at the request limit.
        if (foreground.has(node) || (!node._loadPromise && foreground.size >= limit)) return 0;
        load(node).catch(() => {});
        return 0;
    }

    function prepareFile(path) {
        return prepareNode(find(path));
    }

    // The manifest is mounted once. Index names, not download state, so
    // invalidation and foreground promotion still use the original FS nodes.
    function textureGroup(path) {
        if (textureGroups.has(path)) return textureGroups.get(path);
        const sprites = new Map();
        const base = [], metadata = [], atlas = [];
        let names;
        try { names = FS.readdir(path); }
        catch (_) { names = []; } // Atlas-only or absent optional group.
        for (const name of names) {
            const match = /^(\d+)(?:_\d)?\.(?:webp|png)$/.exec(name);
            if (match) {
                const id = match[1];
                if (!sprites.has(id)) sprites.set(id, []);
                sprites.get(id).push(name);
            } else if (['index.txt', 'index.ka', 'sprites@2x'].includes(name)) {
                base.push(find(path + '/' + name));
            } else if (['vfx.json', 'fightframe.txt', 'kit_schema.txt'].includes(name)) {
                metadata.push(find(path + '/' + name));
            }
        }
        const file = find(path + '.atlas');
        if (file) atlas.push(file, find(path + '.atlas.json'));
        const group = {base, metadata, atlas, sprites, images: new Map()};
        textureGroups.set(path, group);
        return group;
    }

    function spriteNodes(path, group, id) {
        if (!group.images.has(id)) {
            const names = group.sprites.get(id) || [];
            group.images.set(id, names.map(name => find(path + '/' + name)));
        }
        return group.images.get(id);
    }

    function fallbackTextureNodes(path, id, looseOnly) {
        const normPath = normalizePath(path);
        const group = textureGroup(normPath);
        const files = id < 0 ? group.metadata : spriteNodes(normPath, group, String(id));
        return [...(looseOnly ? [] : group.atlas), ...group.base, ...files].filter(node => node?._lazyUrl);
    }

    function queueNode(node) {
        if (!node?._lazyUrl) return;
        currentTargets.add(node);
        if (!node._loaded && !node._loadPromise) prefetchQueue.add(node);
    }

    function prefetchFile(prefetchId, path) {
        if (!prefetchId || prefetchId !== activePrefetchId) return;
        queueNode(find(path));
        schedulePrefetch();
    }

    function prefetchTexture(prefetchId, path, id, looseOnly) {
        if (!prefetchId || prefetchId !== activePrefetchId) return;
        const normPath = normalizePath(path);
        const zip = !looseOnly && find(normPath + '.zip');
        if (zip) {
            queueNode(zip);
        } else {
            for (const node of fallbackTextureNodes(normPath, id, looseOnly)) queueNode(node);
            // A whole loose group, such as clouds, needs its images as well as the index.
            if (id < 0) {
                const group = textureGroup(normPath);
                for (const key of group.sprites.keys()) {
                    for (const node of spriteNodes(normPath, group, key)) queueNode(node);
                }
            }
        }
        schedulePrefetch();
    }

    function prepareTextureFallback(path, id, looseOnly) {
        let state = 1;
        for (const node of fallbackTextureNodes(path, id, looseOnly)) {
            const readiness = prepareNode(node, maxTextureRequests);
            if (readiness === -1) return -1;
            if (readiness === 0) state = 0;
        }
        return state;
    }

    function invalidateNode(node) {
        if (!node || !node._lazyUrl) return;
        releaseReservation(node);
        foreground.delete(node);
        delete node._loaded;
        delete node._loadError;
        delete node._loadPromise;
        node.contents = new Uint8Array(0);
        node.usedBytes = 0;
    }

    function invalidateFile(path) {
        invalidateNode(find(path));
    }

    return {
        find, load, prepareFile, prepareTextureFallback,
        invalidateFile,
        beginPrefetch, confirmPrefetch, prefetchFile, prefetchTexture, endPrefetch, releaseReservation,
    };
}
