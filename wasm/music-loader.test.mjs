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

function fixture({block, fail, budget} = {}) {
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
    return {loader: factory(assets, fetchAsset, budget), requests, errors};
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
    const {loader, requests} = fixture({block: key => key === hash ? gate : null});
    loader.request(1);
    await until(() => requests.includes(hash));
    loader.request(2, true);
    loader.request(2);
    loader.request(2);
    assert.equal(loader.take(), null);
    release();
    assert.equal(new TextDecoder().decode(await until(loader.take)), '23401!');
    assert.equal(loader.take(), null);
    assert.equal(requests.filter(k => k === hash).length, 1);
    assert.equal(requests.filter(k => k === '2').length, 1);
    loader.request(1);
    assert.equal(new TextDecoder().decode(await until(loader.take)), '13401!');
    assert.equal(requests.filter(k => k === hash).length, 1);
});

test('stop or mute invalidates a download and does not queue more chunks', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, requests} = fixture({block: () => gate});
    loader.request(-1);
    assert.equal(requests.length, 0);
    loader.request(1);
    loader.request(-1);
    release();
    await delay(30);
    assert.equal(loader.take(), null);
    assert.ok(!requests.includes(hash));
});

test('failed chunks can be retried and eviction does not disrupt active assembly', async () => {
    let failures = 1;
    const {loader, requests, errors} = fixture({fail: key => key === hash && failures-- > 0, budget: 1});
    loader.request(1);
    await until(() => errors.length);
    assert.equal(loader.take(), null);
    for (const id of [1, 2]) {
        loader.request(id);
        assert.equal(new TextDecoder().decode(await until(loader.take)), id + '3401!');
    }
    assert.equal(requests.filter(k => k === hash).length, 3);
});

test('standby consumes only the selected prefetch and leaves foreground music intact', async () => {
    const {loader} = fixture();
    loader.request(1);
    loader.request(2, true);
    const bank = await until(() => {
        assert.equal(loader.takePrefetched(1), null);
        return loader.takePrefetched(2);
    });
    assert.equal(new TextDecoder().decode(bank), '23401!');
    assert.equal(loader.takePrefetched(2), null);
    assert.equal(new TextDecoder().decode(await until(loader.take)), '13401!');
});

test('battle loading waits for the selected song, then consumes it once', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, requests} = fixture({block: () => gate});
    loader.request(2, true);
    assert.equal(loader.waitingForPrefetch(1, 0), false);
    assert.equal(loader.waitingForPrefetch(2, 10000), true);
    assert.equal(loader.waitingForPrefetch(2, 14999), true);
    release();
    await until(() => !loader.waitingForPrefetch(2, 14999));
    assert.equal(new TextDecoder().decode(loader.takePrefetched(2)), '23401!');
    assert.equal(requests.filter(k => k === '2').length, 1);
    assert.equal(loader.takePrefetched(2), null);
    assert.equal(loader.take(), null);
});

test('a timeout abandons the battle song without replacing foreground music', async () => {
    let release;
    const gate = new Promise(resolve => { release = resolve; });
    const {loader, errors} = fixture({block: key => key === '2' ? gate : null});
    loader.request(1);
    loader.request(2, true);
    assert.equal(loader.waitingForPrefetch(2, 10), true);
    assert.equal(loader.waitingForPrefetch(2, 5010), false);
    assert.equal(errors.length, 1);
    release();
    assert.equal(new TextDecoder().decode(await until(loader.take)), '13401!');
    assert.equal(loader.takePrefetched(2), null);
    assert.equal(loader.waitingForPrefetch(2, 5020), false);
    loader.request(2, true);
    assert.ok(await until(() => loader.takePrefetched(2)));
});

test('failed or muted music releases the loading gate immediately', async () => {
    const {loader, errors} = fixture({fail: key => key === '2'});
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
    const {loader, requests} = fixture({block: () => gate});
    loader.request(1, true);
    loader.request(2, true);
    await until(() => requests.includes('2'));
    loader.request(-1);
    release();
    await delay(30);
    assert.equal(loader.takePrefetched(1), null);
    assert.equal(loader.takePrefetched(2), null);
    assert.equal(loader.take(), null);
    assert.ok(!requests.includes(hash));
});
