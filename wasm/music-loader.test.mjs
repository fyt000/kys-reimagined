import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {gzipSync} from 'node:zlib';
import {createHash, webcrypto} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';

const code = fs.readFileSync(new URL('./music-loader.js', import.meta.url), 'utf8');
const hash = 'a'.repeat(64);
const digest = data => createHash('sha256').update(data).digest('hex');

function fixture({block, fail, budget, holdWorker = false} = {}) {
    const requests = [], errors = [];
    const factory = vm.runInNewContext(code + '\ncreateMusicLoader;', {
        crypto: webcrypto, Response, DecompressionStream, AbortSignal, TextDecoder,
        console: {warn: (...args) => errors.push(args)}
    });
    const assets = {find: path => path, load: async path => { requests.push(path); }};
    async function fetchAsset(url, options) {
        const key = url.split('/').pop().split('.')[0];
        requests.push(key);
        if (block) await block(key);
        if (fail?.(key)) return new Response(null, {status: 503});
        if (key === hash) {
            assert.equal(options.cache, 'force-cache');
            return new Response(gzipSync('0123456'));
        }
        const header = {
            chunks: [hash], copies: [[0, 3, 2], [0, 0, 2]], prefix: 1,
            length: 6, sha256: digest(key + '3401!')
        };
        return new Response(gzipSync(JSON.stringify(header) + '\n' + key + '!'));
    }
    const workers = [];
    function createWorker() {
        const worker = {
            terminate() { this.stopped = true; },
            postMessage(data) {
                if (!data.bank) {
                    this.recycled = data;
                    return;
                }
                assert.equal(data.rate, 44100);
                this.block = Float32Array.from(data.bank).buffer;
                if (!holdWorker) this.send();
            },
            send() { this.onmessage({data: this.block}); }
        };
        workers.push(worker);
        return worker;
    }
    const loader = factory(assets, fetchAsset, budget, createWorker, () => new Uint8Array([1]));
    loader.setRate(44100);
    function take() {
        const heap = new Float32Array(6);
        return loader.read(heap, 0) ? Uint8Array.from(heap) : null;
    }
    return {loader, requests, errors, workers, take};
}

async function until(fn) {
    for (let i = 0; i < 200; i++) {
        const value = fn();
        if (value) return value;
        await delay(5);
    }
    assert.fail('Timed out waiting for music');
}

test('promotes prefetch, shares in-flight samples and plays only latest request', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, take, requests} = fixture({block: key => key === hash ? gate : null});
    loader.request(1);
    await until(() => requests.includes(hash));
    loader.request(2, true);
    loader.request(2);
    loader.request(2);
    assert.equal(take(), null);
    release();
    assert.equal(new TextDecoder().decode(await until(take)), '23401!');
    assert.equal(take(), null);
    assert.equal(requests.filter(k => k === hash).length, 1);
    assert.equal(requests.filter(k => k === '2').length, 1);
    loader.request(1);
    assert.equal(new TextDecoder().decode(await until(take)), '13401!');
    assert.equal(requests.filter(k => k === hash).length, 1);
});

test('stop or mute invalidates a download and does not queue more chunks', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, take, requests} = fixture({block: () => gate});
    loader.request(-1);
    assert.equal(requests.length, 0);
    loader.request(1);
    loader.request(-1);
    release();
    await delay(30);
    assert.equal(take(), null);
    assert.ok(!requests.includes(hash));
});

test('failed chunks can be retried and eviction does not disrupt active assembly', async () => {
    let failures = 1;
    const {loader, take, requests, errors} = fixture({fail: key => key === hash && failures-- > 0, budget: 1});
    loader.request(1);
    await until(() => errors.length);
    assert.equal(take(), null);
    for (const id of [1, 2]) {
        loader.request(id);
        assert.equal(new TextDecoder().decode(await until(take)), id + '3401!');
    }
    assert.equal(requests.filter(k => k === hash).length, 3);
});

test('standby decodes without consuming foreground PCM and promotes without reloading', async () => {
    const {loader, take, workers} = fixture();
    loader.request(1);
    loader.request(2, true);
    await until(() => loader.available(2));
    assert.equal(new TextDecoder().decode(await until(take)), '13401!');
    assert.equal(workers.filter(w => w.recycled).length, 1);
    assert.equal(loader.request(2), true);
    assert.equal(new TextDecoder().decode(take()), '23401!');
    assert.equal(workers.filter(w => w.stopped).length, 1);
    assert.equal(loader.request(2), false);
    assert.equal(take(), null);
});

test('battle loading waits for the selected song, then consumes it once', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, take, requests} = fixture({block: () => gate});
    loader.request(2, true);
    assert.equal(loader.waitingForPrefetch(1, 0), false);
    assert.equal(loader.waitingForPrefetch(2, 10000), true);
    assert.equal(loader.waitingForPrefetch(2, 14999), true);
    release();
    await until(() => !loader.waitingForPrefetch(2, 14999));
    assert.equal(loader.request(2), true);
    assert.equal(new TextDecoder().decode(take()), '23401!');
    assert.equal(requests.filter(k => k === '2').length, 1);
    assert.equal(take(), null);
});

test('a timeout abandons the battle song without replacing foreground music', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, take, errors} = fixture({block: key => key === '2' ? gate : null});
    loader.request(1);
    loader.request(2, true);
    assert.equal(loader.waitingForPrefetch(2, 10), true);
    assert.equal(loader.waitingForPrefetch(2, 5010), false);
    assert.equal(errors.length, 1);
    release();
    assert.equal(new TextDecoder().decode(await until(take)), '13401!');
    assert.equal(!!loader.available(2), false);
    assert.equal(loader.waitingForPrefetch(2, 5020), false);
    loader.request(2, true);
    assert.ok(await until(() => loader.available(2)));
});

test('failed or muted music releases the loading gate immediately', async () => {
    const {loader, take, errors} = fixture({fail: key => key === '2'});
    loader.request(2, true);
    await until(() => errors.length);
    assert.equal(loader.waitingForPrefetch(2, 10), false);
    loader.request(1, true);
    assert.equal(loader.waitingForPrefetch(1, 10), true);
    loader.request(-1);
    assert.equal(loader.waitingForPrefetch(1, 11), false);
});

test('superseded standby requests cannot be consumed after stop or mute', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, take, requests} = fixture({block: () => gate});
    loader.request(1, true);
    loader.request(2, true);
    await until(() => requests.includes('2'));
    loader.request(-1);
    release();
    await delay(30);
    assert.equal(!!loader.available(1), false);
    assert.equal(!!loader.available(2), false);
    assert.equal(take(), null);
    assert.ok(!requests.includes(hash));
});

test('battle gating includes worker preparation and ignores stale worker replies', async () => {
    const {loader, workers, take} = fixture({holdWorker: true});
    loader.request(1, true);
    await until(() => workers.length);
    assert.equal(loader.waitingForPrefetch(1, 50), true);
    assert.equal(loader.waitingForPrefetch(1, 5050), false);
    assert.ok(workers[0].stopped);
    loader.request(2);
    await until(() => workers.length === 2);
    workers[0].send();
    assert.equal(take(), null);
    workers[1].send();
    assert.ok(take());
    loader.request(-1);
    assert.ok(workers[1].stopped);
});

test('worker errors release the loading gate and the song can be retried', async () => {
    const {loader, workers, errors} = fixture({holdWorker: true});
    loader.request(2, true);
    await until(() => workers.length);
    workers[0].onmessage({data: {error: 'bad bank'}});
    assert.ok(workers[0].stopped);
    assert.equal(errors.length, 1);
    assert.equal(loader.waitingForPrefetch(2, 0), false);
    assert.equal(loader.request(2), true);
    await until(() => workers.length === 2);
});
