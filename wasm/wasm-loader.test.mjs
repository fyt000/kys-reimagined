import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {gzipSync} from 'node:zlib';

const source = fs.readFileSync(new URL('./wasm-loader.js', import.meta.url), 'utf8');
const binary = Buffer.from('0061736d010000000105016000017f03020100070a0106616e7377657200000a06010400412a0b', 'hex');

function loader(fetch) {
    return vm.runInNewContext(source + '\nloadGzipWasm;', {
        fetch, Response, TransformStream, DecompressionStream, WebAssembly
    });
}

test('streams gzip from an ordinary static response into a working WASM instance', async () => {
    const requests = [];
    const gzip = gzipSync(binary);
    const progress = [];
    const load = loader(async url => {
        requests.push(url);
        const stream = new ReadableStream({start(controller) {
            controller.enqueue(gzip.subarray(0, 8));
            controller.enqueue(gzip.subarray(8));
            controller.close();
        }});
        return new Response(stream, {headers: {'Content-Type': 'application/gzip', 'Content-Length': String(gzip.length)}});
    });
    const result = await load('kyschess.wasm.gz', {}, {
        onProgress: (received, total) => progress.push([received, total]),
        onDownloadComplete: () => progress.push('complete'),
    });
    assert.equal(result.instance.exports.answer(), 42);
    assert.ok(result.module instanceof WebAssembly.Module);
    assert.deepEqual(requests, ['kyschess.wasm.gz']);
    assert.deepEqual(progress, [[0, gzip.length], [8, gzip.length], [gzip.length, gzip.length], 'complete']);
});

test('reports received WASM payload bytes without a reliable response length', async () => {
    const gzip = gzipSync(binary);
    for (const headers of [{}, {'Content-Encoding': 'gzip', 'Content-Length': '123'}]) {
        const progress = [];
        const load = loader(async () => new Response(gzip, {headers}));
        const result = await load('kyschess.wasm.gz', {}, {
            onProgress: (received, total) => progress.push([received, total]),
        });
        assert.equal(result.instance.exports.answer(), 42);
        assert.deepEqual(progress, [[0, null], [gzip.length, null]]);
    }
});

test('reports an HTTP failure without attempting to instantiate the error document', async () => {
    const load = loader(async () => new Response('Not found', {status: 404}));
    await assert.rejects(load('kyschess.wasm.gz', {}), /HTTP 404 for kyschess.wasm.gz/);
});

test('rejects damaged gzip and invalid decompressed WASM', async () => {
    for (const bytes of [Buffer.from('not gzip'), gzipSync(Buffer.from('not wasm'))]) {
        const load = loader(async () => new Response(bytes));
        await assert.rejects(load('kyschess.wasm.gz', {}));
    }
});

test('propagates a network failure', async () => {
    const load = loader(async () => { throw new Error('connection failed'); });
    await assert.rejects(load('kyschess.wasm.gz', {}), /connection failed/);
});

test('manifest assets reuse only matching content and preserve request options', async () => {
    const requests = [];
    const create = vm.runInNewContext(source + '\ncreateManifestFetch;');
    const request = async (url, options) => requests.push([url, options]);
    const signal = new AbortController().signal;
    for (const hash of ['a+/=', 'a+/=', 'b+/=']) {
        const get = create({files: ['/game/fight.zip'], hashes: [hash]}, request);
        await get('kys/game/fight.zip', {cache: 'no-cache', priority: 'low', signal});
        assert.equal(requests.at(-1)[1].integrity, 'sha256-' + hash);
    }
    assert.equal(requests[0][0], 'kys/game/fight.zip?v=a%2B%2F%3D');
    assert.equal(requests[0][0], requests[1][0]);
    assert.notEqual(requests[1][0], requests[2][0]);
    assert.equal(requests[0][1].cache, 'force-cache');
    assert.equal(requests[0][1].priority, 'low');
    assert.equal(requests[0][1].signal, signal);
    const get = create({files: ['/game/fight.zip'], hashes: ['a+/=']}, request);
    await get('kys/game/fight.zip', {cache: 'reload'});
    assert.equal(requests.at(-1)[1].cache, 'reload');
    await get('kys_manifest.js', {cache: 'no-cache'});
    assert.deepEqual(requests.at(-1), ['kys_manifest.js', {cache: 'no-cache'}]);
});

function lazyAssets(paths, fetchAsset, progressForAsset, navigator = {}) {
    const nodes = new Map(paths.map(path => [path, {_lazyUrl: 'kys' + path}]));
    const FS = {readdir(dir) {
        return ['.', '..', ...paths.filter(path => path.startsWith(dir + '/')).map(path => path.slice(dir.length + 1))];
    }, lookupPath(path) {
        const node = nodes.get(path);
        if (!node) throw new Error('ENOENT');
        return {node};
    }};
    const create = vm.runInNewContext(source + '\ncreateLazyAssetLoader;', {
        fetch: fetchAsset, Response, TransformStream, Uint8Array, setTimeout, navigator,
    });
    return {assets: create(FS, fetchAsset, progressForAsset), nodes, FS};
}

test('reports partial boot asset bytes while sharing and completing a lazy file read', async () => {
    const path = '/game/font/wasm/chinese.ttf';
    const progress = [];
    let resolveFirstChunk;
    let resolveLastChunk;
    const firstChunk = new Promise(resolve => { resolveFirstChunk = resolve; });
    const lastChunk = new Promise(resolve => { resolveLastChunk = resolve; });
    let streamController;
    const stream = new ReadableStream({start(controller) { streamController = controller; }});
    const requests = [];
    const {assets, nodes} = lazyAssets([path], async url => {
        requests.push(url);
        return new Response(stream, {headers: {'Content-Encoding': 'gzip', 'Content-Length': '99'}});
    }, () => ({
        onProgress(received) {
            progress.push(received);
            if (received === 2) resolveFirstChunk();
            if (received === 3) resolveLastChunk();
        },
        onComplete: () => progress.push('complete'),
    }));
    const node = nodes.get(path);
    node._lazySize = 3;
    const pending = assets.load(node);
    streamController.enqueue(Uint8Array.of(1, 2));
    await firstChunk;
    assert.deepEqual(progress, [0, 2]);
    assert.equal(node._loaded, undefined);
    assert.equal(assets.load(node), pending);
    streamController.enqueue(Uint8Array.of(3));
    await lastChunk;
    assert.deepEqual(progress, [0, 2, 3]);
    assert.equal(node._loaded, undefined);
    streamController.close();
    await pending;
    assert.deepEqual(requests, ['kys' + path]);
    assert.deepEqual(progress, [0, 2, 3, 'complete']);
    assert.deepEqual(node.contents, Uint8Array.of(1, 2, 3));
});

test('portraits stay pending without blocking and share a request with a file open', async () => {
    const finishes = [];
    const requests = [];
    const {assets, nodes} = lazyAssets(['/game/resource/head/index.ka', '/game/resource/head/7.webp'], url => {
        requests.push(url);
        return new Promise(resolve => { finishes.push(resolve); });
    });
    const path = '/game/resource/head';
    assert.equal(assets.prepareTextureFallback(path, 7), 0);
    const node = nodes.get(path + '/7.webp');
    const pending = assets.load(node);
    assert.equal(assets.load(node), pending);
    assert.equal(assets.prepareTextureFallback(path, 7), 0);
    assert.equal(requests.length, 2);
    assert.equal(node._loaded, undefined);
    finishes[1](new Response(new Uint8Array([1, 2, 3])));
    await pending;
    assert.deepEqual(node.contents, new Uint8Array([1, 2, 3]));
    assert.equal(node.usedBytes, 3);
    assert.equal(node._loaded, true);
    // The index is still pending, so group initialization must still wait.
    assert.equal(assets.prepareTextureFallback(path, 7), 0);
    finishes[0](new Response('index'));
    await assets.load(nodes.get(path + '/index.ka'));
    assert.equal(assets.prepareTextureFallback(path, 7), 1);
});

test('loose battle effects load clip metadata and density before use', async () => {
    const path = '/game/resource/battle_vfx/common';
    const files = [path + '/index.txt', path + '/sprites@2x', path + '/vfx.json', path + '/7.webp'];
    const {assets, nodes} = lazyAssets(files, async () => new Response('data'));
    assert.equal(assets.prepareTextureFallback(path, -1, true), 0);
    for (const file of files.slice(0, 3)) {
        assert.ok(nodes.get(file)._loadPromise, file);
        await assets.load(nodes.get(file));
    }
    assert.equal(assets.prepareTextureFallback(path, -1, true), 1);
    assert.equal(nodes.get(files[3])._loaded, undefined);
    assert.equal(assets.prepareTextureFallback(path, 7, true), 0);
    assert.ok(nodes.get(path + '/sprites@2x')._loadPromise);
    await Promise.all([...nodes.values()].map(node => assets.load(node)));
    assert.equal(assets.prepareTextureFallback(path, 7, true), 1);
});

test('ready portraits and their indices are reused without further fetches', async () => {
    let requests = 0;
    const {assets, nodes} = lazyAssets(['/head/index.txt', '/head/2.png'], async () => {
        requests++;
        return new Response('image');
    });
    assert.equal(assets.prepareTextureFallback('/head', 2), 0);
    await Promise.all([...nodes.values()].map(node => assets.load(node)));
    assert.equal(assets.prepareTextureFallback('/head', 2), 1);
    assert.equal(assets.prepareTextureFallback('/head', 2), 1);
    assert.equal(requests, 2);
});

test('ZIP prefetch uses the archive even when loose files and an atlas coexist', async () => {
    const requests = [];
    const files = ['/icons.zip', '/icons.atlas', '/icons.atlas.json', '/icons/index.txt', '/icons/1.webp'];
    const {assets, nodes} = lazyAssets(files, async url => {
        requests.push(url);
        return url.endsWith('.zip') ? new Response('asset') : new Response('unavailable', {status: 503});
    });
    for (const node of nodes.values()) node._lazySize = 5;
    const encounter = assets.beginPrefetch();
    assets.prefetchTexture(encounter, '/icons', 1);
    assets.prefetchTexture(encounter, '/icons', 2);
    await waitForRequests(requests, 1);
    await nodes.get('/icons.zip')._loadPromise;
    assert.equal(assets.prepareFile('/icons.zip'), 1);
    assert.deepEqual(requests, ['kys/icons.zip']);
});

test('fallback preparation fetches atlas metadata and disk files', async () => {
    const requests = [];
    const files = ['/icons.atlas', '/icons.atlas.json', '/icons/1.webp'];
    const {assets, nodes} = lazyAssets(files, async url => {
        requests.push(url);
        return new Response('asset');
    });
    assert.equal(assets.prepareFile('/icons.zip'), 2);
    assert.equal(assets.prepareTextureFallback('/icons', 1), 0);
    await Promise.all([...nodes.values()].map(node => assets.load(node)));
    assert.equal(assets.prepareTextureFallback('/icons', 1), 1);
    assert.equal(assets.prepareTextureFallback('/icons', 2), 1);
    assert.deepEqual(requests, files.map(path => 'kys' + path));
});

test('failed background images report failure without decoding empty data or refetching every frame', async () => {
    for (const result of [() => new Response('missing', {status: 404}), () => { throw new Error('offline'); }]) {
        let requests = 0;
        const {assets, nodes} = lazyAssets(['/head/1.webp'], async () => {
            requests++;
            return result();
        });
        assert.equal(assets.prepareTextureFallback('/head', 1), 0);
        const node = nodes.get('/head/1.webp');
        await assert.rejects(assets.load(node), /HTTP 404|offline/);
        assert.equal(assets.prepareTextureFallback('/head', 1), -1);
        assert.equal(node._loaded, undefined);
        assert.equal(node.contents, undefined);
        assert.equal(requests, 1);
    }
});

test('absent optional images do not fetch nonexistent files', () => {
    const {assets} = lazyAssets([], () => assert.fail('unexpected fetch'));
    assert.equal(assets.prepareTextureFallback('/optional', 10), 1);
});

test('battle preparation shares ready files and absorbs one transient HTTP failure in the same request', async () => {
    const requests = [];
    const {assets, nodes} = lazyAssets(['/fight.zip', '/terrain/7.webp', '/sound/atk01.wav'], async url => {
        requests.push(url);
        if (url.endsWith('atk01.wav') && requests.filter(path => path === url).length === 1)
            return new Response('try again', {status: 503});
        return new Response('asset');
    });
    assert.equal(assets.prepareFile('/fight.zip'), 0);
    assert.equal(assets.prepareTextureFallback('/terrain', -1), 1);
    assert.equal(assets.prepareTextureFallback('/terrain', 7), 0);
    assert.equal(assets.prepareFile('/sound/atk01.wav'), 0);
    assert.equal(assets.prepareFile('/sound/optional.wav'), 2);
    await Promise.all([...nodes.values()].map(node => assets.load(node)));
    assert.equal(assets.prepareFile('/sound/atk01.wav'), 1);
    assert.equal(assets.prepareFile('/fight.zip'), 1);
    assert.deepEqual(requests, ['kys/fight.zip', 'kys/terrain/7.webp', 'kys/sound/atk01.wav', 'kys/sound/atk01.wav']);
});

async function waitForRequests(requests, count) {
    for (let turn = 0; requests.length < count && turn < 100; ++turn)
        await new Promise(resolve => setTimeout(resolve, 1));
    assert.equal(requests.length, count);
}

test('roster prefetch yields to foreground demand, shares in-flight packs, and drops queued work on exit', async () => {
    const requests = [];
    const replies = new Map();
    const {assets, nodes} = lazyAssets(['/icon.webp', '/a.zip', '/b.zip', '/c.zip'], (url, options) => {
        requests.push([url, options.priority]);
        return new Promise(resolve => replies.set(url, resolve));
    });
    for (const node of nodes.values()) node._lazySize = 2;
    const encounter = assets.beginPrefetch();
    for (const group of ['/a', '/b', '/c']) assets.prefetchTexture(encounter, group, -1);
    const icon = assets.load(nodes.get('/icon.webp'));
    await waitForRequests(requests, 1);
    assert.deepEqual(requests, [['kys/icon.webp', 'auto']]);
    replies.get('kys/icon.webp')(new Response('ok'));
    await icon;
    await waitForRequests(requests, 3);
    assert.deepEqual(requests.slice(1), [['kys/a.zip', 'low'], ['kys/b.zip', 'low']]);

    const existing = nodes.get('/a.zip')._loadPromise;
    assert.equal(assets.load(nodes.get('/a.zip')), existing);
    assets.endPrefetch(encounter);
    replies.get('kys/a.zip')(new Response('ok'));
    replies.get('kys/b.zip')(new Response('ok'));
    await existing;
    await new Promise(resolve => setTimeout(resolve, 5));
    assert.equal(requests.length, 3);
    assert.equal(nodes.get('/c.zip')._loadPromise, undefined);
});

test('confirmed battle scales both request and byte limits while management stays bounded', async () => {
    for (const [navigator, limit, mib] of [
        [{}, 8, 16], [{deviceMemory: 2}, 6, 8], [{deviceMemory: 8}, 12, 24],
        [{deviceMemory: 8, connection: {saveData: true}}, 6, 8],
    ]) {
        for (const bytes of [1, 4 * 1024 * 1024]) {
            const paths = Array.from({length: 14}, (_, i) => '/' + i);
            const requests = [];
            const {assets, nodes} = lazyAssets(paths, url => {
                requests.push(url);
                return new Promise(() => {});
            }, undefined, navigator);
            const scope = assets.beginPrefetch();
            for (const path of paths) {
                nodes.get(path)._lazySize = bytes;
                assets.prefetchFile(scope, path);
            }
            await waitForRequests(requests, 2);
            assets.confirmPrefetch(scope);
            await waitForRequests(requests, bytes === 1 ? limit : mib / 4);
            assets.endPrefetch(scope);
        }
    }
});

test('confirmed battle overlaps loose clouds and sound downloads with a required pack', async () => {
    const paths = ['/cloud', '/cloud/index.txt', '/cloud/0.webp', '/cloud/1_1.png', '/cloud/extra.json',
        '/sound/e01.wav', '/sound/e02.wav', '/sound/e03.wav', '/sound/e04.wav', '/map.zip'];
    const requests = [];
    const replies = new Map();
    const {assets, nodes} = lazyAssets(paths, url => {
        requests.push(url);
        return new Promise(resolve => replies.set(url, resolve));
    });
    for (const node of nodes.values()) node._lazySize = 2;
    const current = assets.beginPrefetch();
    const pack = assets.load(nodes.get('/map.zip'));
    assets.prefetchTexture(current, '/cloud', -1);
    for (const path of ['/sound/e01.wav', '/sound/e01.wav', '/sound/missing.wav',
                       '/sound/e02.wav', '/sound/e03.wav', '/sound/e04.wav'])
        assets.prefetchFile(current, path);
    assets.confirmPrefetch(current);
    await waitForRequests(requests, 8);
    assert.deepEqual(requests, ['kys/map.zip', 'kys/cloud/index.txt', 'kys/cloud/0.webp',
        'kys/cloud/1_1.png', 'kys/sound/e01.wav', 'kys/sound/e02.wav', 'kys/sound/e03.wav', 'kys/sound/e04.wav']);
    const clip = nodes.get('/sound/e01.wav');
    const pending = clip._loadPromise;
    assert.equal(assets.prepareFile('/sound/e01.wav'), 0);
    assert.equal(clip._loadPromise, pending);
    replies.get('kys/sound/e01.wav')(new Response('ok'));
    await pending;
    assert.equal(assets.prepareFile('/sound/e01.wav'), 1);
    for (const [url, send] of replies) if (url !== 'kys/sound/e01.wav') send(new Response('ok'));
    await Promise.all([pack, ...Array.from(nodes.values(), node => node._loadPromise)]);
    assert.equal(assets.prepareFile('/sound/e02.wav'), 1);
    assets.endPrefetch(current);
});

test('prefetch counts retained compressed bytes across encounters until ordinary loading uses them', async () => {
    const requests = [];
    const size = 5 * 1024 * 1024;
    const {assets, nodes} = lazyAssets(['/large.zip', '/next.zip', '/small.zip', '/unknown.zip'], async url => {
        requests.push(url);
        return new Response(url.endsWith('/large.zip') ? new Uint8Array(size) : 'ok');
    });
    nodes.get('/large.zip')._lazySize = size;
    nodes.get('/next.zip')._lazySize = 4 * 1024 * 1024;
    nodes.get('/small.zip')._lazySize = 2;
    const oldEncounter = assets.beginPrefetch();
    assets.prefetchTexture(oldEncounter, '/large', -1);
    await waitForRequests(requests, 1);
    await nodes.get('/large.zip')._loadPromise;

    const encounter = assets.beginPrefetch();
    assets.prefetchTexture(encounter, '/large', -1);
    assets.prefetchTexture(encounter, '/next', -1);
    assets.prefetchTexture(encounter, '/small', -1);
    assets.prefetchTexture(encounter, '/unknown', -1);
    assets.endPrefetch(oldEncounter);
    await waitForRequests(requests, 2);
    assert.deepEqual(requests, ['kys/large.zip', 'kys/small.zip']);

    assert.equal(assets.prepareFile('/large.zip'), 1);
    await waitForRequests(requests, 3);
    assert.equal(requests.at(-1), 'kys/next.zip');
});

test('a reroll reclaims obsolete fighters before confirmation without discarding shared heads', async () => {
    const paths = ['/ally.zip', '/old.zip', '/new.zip'];
    const requests = [];
    const {assets, nodes} = lazyAssets(paths, async url => {
        requests.push(url);
        return new Response(new Uint8Array(4 * 1024 * 1024));
    });
    for (const node of nodes.values()) node._lazySize = 4 * 1024 * 1024;
    for (const enemy of ['/old', '/new']) {
        const scope = assets.beginPrefetch();
        assets.prefetchTexture(scope, '/ally', -1);
        assets.prefetchTexture(scope, enemy, -1);
        await waitForRequests(requests, enemy === '/old' ? 2 : 3);
        await Promise.all([...nodes.values()].map(node => node._loadPromise));
    }
    assert.deepEqual(requests, paths.map(path => 'kys' + path));
    assert.equal(nodes.get('/old.zip').usedBytes, 0);
    assert.equal(assets.prepareFile('/ally.zip'), 1);
    assert.equal(assets.prepareFile('/new.zip'), 1);
});

test('confirmed loading can reclaim old speculation but keeps reused and opened files', async () => {
    const requests = [];
    const sizes = new Map([['/used', 1], ['/reused.zip', 3], ['/sold.zip', 5], ['/terrain.zip', 10]]);
    const {assets, nodes} = lazyAssets([...sizes.keys()], async url => {
        requests.push(url);
        return new Response(new Uint8Array(nodes.get(url.slice(3))._lazySize));
    });
    for (const [path, mb] of sizes) nodes.get(path)._lazySize = mb * 1024 * 1024;
    const old = assets.beginPrefetch();
    assets.prefetchFile(old, '/used');
    assets.prefetchTexture(old, '/reused', -1);
    await waitForRequests(requests, 2);
    await Promise.all(requests.map(url => nodes.get(url.slice(3))._loadPromise));
    assert.equal(assets.prepareFile('/used'), 1);
    assets.prefetchTexture(old, '/sold', -1);
    await waitForRequests(requests, 3);
    const sold = nodes.get('/sold.zip');
    await sold._loadPromise;
    assets.endPrefetch(old);

    const next = assets.beginPrefetch();
    assets.prefetchTexture(next, '/reused', -1);
    assets.prefetchTexture(next, '/terrain', -1);
    assets.confirmPrefetch(next);
    await waitForRequests(requests, 4);
    await nodes.get('/terrain.zip')._loadPromise;
    assert.deepEqual(requests, ['kys/used', 'kys/reused.zip', 'kys/sold.zip', 'kys/terrain.zip']);
    assert.equal(assets.prepareFile('/used'), 1);
    assert.equal(assets.prepareFile('/reused.zip'), 1);
    assert.equal(sold.usedBytes, 0);
    assert.equal(sold.contents.byteLength, 0);
    assert.equal(assets.prepareFile('/sold.zip'), 0);
    await sold._loadPromise;
    assert.equal(assets.prepareFile('/sold.zip'), 1);
    assert.equal(requests.length, 5);
});

test('a confirmed scope waits for obsolete in-flight bytes before reclaiming them', async () => {
    const requests = [];
    let finish;
    const {assets, nodes} = lazyAssets(['/old', '/needed'], url => {
        requests.push(url);
        if (url === 'kys/old') return new Promise(resolve => { finish = resolve; });
        return Promise.resolve(new Response('ok'));
    });
    const old = nodes.get('/old');
    old._lazySize = 8 * 1024 * 1024;
    nodes.get('/needed')._lazySize = 9 * 1024 * 1024;
    assets.prefetchFile(assets.beginPrefetch(), '/old');
    await waitForRequests(requests, 1);
    const current = assets.beginPrefetch();
    assets.confirmPrefetch(current);
    assets.prefetchFile(current, '/needed');
    await new Promise(resolve => setTimeout(resolve, 5));
    assert.deepEqual(requests, ['kys/old']);
    finish(new Response(new Uint8Array(old._lazySize)));
    await waitForRequests(requests, 2);
    await nodes.get('/needed')._loadPromise;
    assert.equal(old.usedBytes, 0);
    assert.equal(assets.prepareFile('/needed'), 1);
});

test('an overestimated pack releases its unused reservation and retains only the received bytes', async () => {
    const requests = [];
    const {assets, nodes} = lazyAssets(['/small.zip', '/next.zip'], async url => {
        requests.push(url);
        return new Response('ok');
    });
    const small = nodes.get('/small.zip');
    small._lazySize = 8 * 1024 * 1024;
    nodes.get('/next.zip')._lazySize = 4 * 1024 * 1024;
    const encounter = assets.beginPrefetch();
    assets.prefetchTexture(encounter, '/small', -1);
    assets.prefetchTexture(encounter, '/next', -1);
    await waitForRequests(requests, 2);
    assert.equal(small.usedBytes, 2);
    assert.equal(small.contents.buffer.byteLength, 2);
});

test('a speculative failure or stale size can be followed by a normal required fetch', async () => {
    for (const firstResponse of [new Response('missing', {status: 503}), new Response('longer than declared')]) {
        const requests = [];
        let respond;
        const {assets, nodes} = lazyAssets(['/fight.zip'], (url, options) => {
            requests.push(options.priority);
            return requests.length === 1 ? new Promise(resolve => { respond = resolve; }) : Promise.resolve(new Response('valid'));
        });
        const node = nodes.get('/fight.zip');
        node._lazySize = 2;
        assets.prefetchTexture(assets.beginPrefetch(), '/fight', -1);
        await waitForRequests(requests, 1);
        const failedPrefetch = node._loadPromise;
        respond(firstResponse);
        await assert.rejects(failedPrefetch, /503|exceeds/);
        assert.equal(node._loadError, undefined);
        assert.equal(node._loaded, undefined);
        assert.equal(assets.prepareFile('/fight.zip'), 0);
        await node._loadPromise;
        assert.deepEqual(requests, ['low', 'auto']);
        assert.equal(node.usedBytes, 5);
    }
});

test('foreground demand starts a fresh request while an oversized prefetch is cancelling', async () => {
    const requests = [];
    let releaseCancel;
    let startedCancel;
    const cancelling = new Promise(resolve => { startedCancel = resolve; });
    const cancelled = new Promise(resolve => { releaseCancel = resolve; });
    let respond;
    const {assets, nodes} = lazyAssets(['/fight.zip'], (url, options) => {
        requests.push(options.priority);
        return requests.length === 1 ? new Promise(resolve => { respond = resolve; }) : Promise.resolve(new Response('valid'));
    });
    const node = nodes.get('/fight.zip');
    node._lazySize = 2;
    assets.prefetchTexture(assets.beginPrefetch(), '/fight', -1);
    await waitForRequests(requests, 1);
    const failedPrefetch = node._loadPromise;
    respond(new Response(new ReadableStream({
        start(controller) { controller.enqueue(new Uint8Array(5)); },
        cancel() { startedCancel(); return cancelled; }
    })));
    await cancelling;
    assert.equal(assets.prepareFile('/fight.zip'), 0);
    await node._loadPromise;
    releaseCancel();
    await assert.rejects(failedPrefetch, /exceeds/);
    assert.equal(assets.prepareFile('/fight.zip'), 1);
    assert.equal(node._loadError, undefined);
    assert.equal(node.usedBytes, 5);
    assert.deepEqual(requests, ['low', 'auto']);
});

test('permanent failure is terminal until reload, including after one transport retry', async () => {
    for (const [status, attempts] of [[404, 1], [503, 2], [0, 2]]) {
        let calls = 0;
        const {assets, nodes} = lazyAssets(['/fight.zip'], async () => {
            ++calls;
            if (!status) throw new TypeError('offline');
            return new Response('missing', {status});
        });
        assert.equal(assets.prepareFile('/fight.zip'), 0);
        await assert.rejects(nodes.get('/fight.zip')._loadPromise, /HTTP|offline/);
        for (let frame = 0; frame < 10; ++frame) assert.equal(assets.prepareFile('/fight.zip'), -1);
        assert.equal(calls, attempts);
    }
});

test('superseded in-flight download cannot overwrite a newer retry payload', async () => {
    let resolveStale;
    let calls = 0;
    const {assets, nodes} = lazyAssets(['/loose/1.webp'], () => {
        calls++;
        if (calls === 1) {
            return new Promise(resolve => { resolveStale = resolve; });
        }
        return Promise.resolve(new Response('fresh-bytes'));
    });
    const node = nodes.get('/loose/1.webp');
    assert.equal(assets.prepareFile('/loose/1.webp'), 0);
    const stalePromise = node._loadPromise;

    assets.invalidateFile('/loose/1.webp');
    assert.equal(assets.prepareFile('/loose/1.webp'), 0);
    await node._loadPromise;
    assert.equal(Buffer.from(node.contents).toString(), 'fresh-bytes');

    resolveStale(new Response('stale-bytes'));
    await stalePromise;
    assert.equal(Buffer.from(node.contents).toString(), 'fresh-bytes');
    assert.equal(node._loaded, true);
});

test('loose texture misses share a foreground limit and resume on the next poll', async () => {
    const paths = Array.from({length: 30}, (_, i) => '/cloud/' + i + '.webp');
    const requests = [];
    const {assets, nodes} = lazyAssets(paths, async url => {
        requests.push(url);
        return new Response('x');
    });
    const poll = i => assets.prepareTextureFallback('/cloud', i);
    for (let i = 0; i < paths.length; ++i) assert.equal(poll(i), 0);
    assert.equal(requests.length, 12);
    await Promise.all([...nodes.values()].map(node => node._loadPromise));
    for (let i = 12; i < paths.length; ++i) assert.equal(poll(i), 0);
    assert.equal(requests.length, 24);
    assert.equal(poll(0), 1);
    await Promise.all([...nodes.values()].map(node => node._loadPromise));
    for (let i = 24; i < paths.length; ++i) assert.equal(poll(i), 0);
    await Promise.all([...nodes.values()].map(node => node._loadPromise));
    for (let i = 0; i < paths.length; ++i) assert.equal(poll(i), 1);
    assert.deepEqual(requests, paths.map(path => 'kys' + path));
});

test('a whole loose group and individual frames share one directory index', async () => {
    const paths = ['/cloud/index.ka', '/cloud/0.webp', '/cloud/1_0.png', '/cloud/1_9.webp', '/cloud/note.txt', '/cloud/1_10.webp'];
    const requests = [];
    const {assets, nodes, FS} = lazyAssets(paths, async url => {
        requests.push(url);
        return new Response('x');
    });
    const {readdir, lookupPath} = FS;
    let scans = 0;
    const lookups = [];
    FS.readdir = dir => { ++scans; return readdir(dir); };
    FS.lookupPath = path => { lookups.push(path); return lookupPath(path); };
    for (const node of nodes.values()) node._lazySize = 1;
    const id = assets.beginPrefetch();
    assets.prefetchTexture(id, '/cloud/', -1);
    assets.confirmPrefetch(id);
    await waitForRequests(requests, 4);
    await Promise.all([...nodes.values()].map(node => node._loadPromise));
    const before = lookups.length;
    for (let sprite = 0; sprite < 10; ++sprite) {
        assert.equal(assets.prepareTextureFallback('//cloud', sprite), 1);
    }
    assert.equal(scans, 1);
    assert.equal(lookups.length, before);
    assert.deepEqual(requests, paths.slice(0, 4).map(path => 'kys' + path));
    assets.invalidateFile('/cloud/1_9.webp');
    assert.equal(assets.prepareTextureFallback('/cloud', 1), 0);
    await nodes.get('/cloud/1_9.webp')._loadPromise;
    assert.equal(requests.at(-1), 'kys/cloud/1_9.webp');
    assert.equal(scans, 1);
    assets.endPrefetch(id);
});

test('an atlas can exist without a loose texture directory', async () => {
    const {assets, nodes, FS} = lazyAssets(['/sky.atlas', '/sky.atlas.json'], async () => new Response('x'));
    FS.readdir = () => { throw new Error('ENOENT'); };
    assert.equal(assets.prepareTextureFallback('/sky', 2, true), 1);
    assert.equal(assets.prepareTextureFallback('/sky', 2, false), 0);
    await Promise.all([...nodes.values()].map(node => node._loadPromise));
    assert.equal(assets.prepareTextureFallback('/sky', 2, false), 1);
});

test('loose fallback normalizes duplicate separators and shares a single request', async () => {
    let calls = 0;
    const {assets, nodes} = lazyAssets(['/res/pack/7.webp'], async () => {
        ++calls;
        return new Response('img');
    });
    assert.equal(assets.prepareTextureFallback('/res//pack', 7, false), 0);
    await nodes.get('/res/pack/7.webp')._loadPromise;
    assert.equal(assets.prepareTextureFallback('/res/pack', 7, false), 1);
    assert.equal(calls, 1);
});

test('a superseded foreground response cannot cancel or clear a newer prefetch reservation', async () => {
    let resolveStale;
    let resolvePrefetch;
    const {assets, nodes} = lazyAssets(['/res/0.webp'], (url, options) => {
        if (options.priority === 'auto') {
            return new Promise(resolve => { resolveStale = resolve; });
        }
        return new Promise(resolve => { resolvePrefetch = resolve; });
    });
    const node = nodes.get('/res/0.webp');
    node._lazySize = 5;

    assert.equal(assets.prepareFile('/res/0.webp'), 0);
    const stalePromise = node._loadPromise;

    assets.invalidateFile('/res/0.webp');
    assets.prefetchTexture(assets.beginPrefetch(), '/res', 0, true);
    await new Promise(resolve => setTimeout(resolve, 10));
    const activePrefetch = node._loadPromise;
    assert.ok(activePrefetch && activePrefetch !== stalePromise);

    // Resolve the superseded foreground request with a body larger than node._lazySize.
    resolveStale(new Response(new Uint8Array(10)));
    await stalePromise;
    assert.equal(node._loadPromise, activePrefetch);
    assert.equal(node._loaded, undefined);

    resolvePrefetch(new Response(new Uint8Array([1, 2, 3, 4, 5])));
    await activePrefetch;
    assert.equal(node._loaded, true);
    assert.deepEqual(node.contents, new Uint8Array([1, 2, 3, 4, 5]));
});
