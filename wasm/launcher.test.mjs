import assert from 'node:assert/strict';
import {createHash, webcrypto} from 'node:crypto';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';
import {gzipSync} from 'node:zlib';

const source = fs.readFileSync(new URL('./launcher.js', import.meta.url), 'utf8');
const version = 'a'.repeat(24);
const files = {
    'kyschess.wasm.gz': 'kyschess.wasm.gz?v=engine%2B%2F%3D',
    'sprite-worker.js': 'sprite-worker.js?v=sprites',
};
const page = 'https://example.test/kys/kyschess.html?online#play';

function launch(current, href = page) {
    const requests = [], visits = [];
    const integrity = [];
    const listeners = {};
    const window = {
        addEventListener(name, handler) { listeners[name] = handler; },
        removeEventListener(name) { delete listeners[name]; },
    };
    class HTMLScriptElement {}
    const status = {};
    const create = vm.runInNewContext(source + '\ncreateLauncher', {
        URL, AbortController, setTimeout, clearTimeout, window, HTMLScriptElement, navigator: {onLine: true},
        document: {getElementById: () => status},
        history: {replaceState: (_, __, url) => visits.push(url)},
        location: {href, replace: url => visits.push(url)},
        async fetch(url, options) {
            requests.push([url, options.cache]);
            integrity.push(options.integrity);
            if (!current) throw new Error('offline');
            return Response.json(current);
        },
    });
    const launcher = create(version, files);
    function failScript(name = 'kyschess.js') {
        const target = new HTMLScriptElement();
        target.src = new URL(name + '?v=glue', page).href;
        target.integrity = 'sha256-test';
        listeners.error({target});
    }
    return {launcher, visits, requests, failScript, status, integrity, listeners};
}

test('a stale page refreshes once, preserves online mode and reuses unchanged WASM', async () => {
    const next = 'b'.repeat(24);
    const first = launch(next);
    assert.equal(await first.launcher.ready(), false);
    assert.deepEqual(first.requests, [['kys-version.json', 'no-store']]);
    assert.equal(first.visits.length, 1);
    const retry = new URL(first.visits[0]);
    assert.ok(retry.searchParams.has('kys-refresh'));
    assert.ok(retry.searchParams.has('online'));
    assert.equal(retry.hash, '#play');
    const second = launch(next, retry.href);
    assert.equal(await second.launcher.ready(), true);
    await second.launcher.fetchWasm('kyschess.wasm.gz');
    assert.deepEqual(second.requests.at(-1), [files['kyschess.wasm.gz'], 'force-cache']);
    assert.deepEqual(second.visits, []);
    second.launcher.started();
    assert.equal(new URL(second.visits[0]).searchParams.has('kys-refresh'), false);
});

test('an update permits one engine recovery even without AbortSignal.timeout', async () => {
    const first = launch('b'.repeat(24));
    assert.equal(await first.launcher.ready(), false);
    const updated = launch(version, first.visits[0]);
    assert.equal(await updated.launcher.ready(), true);
    assert.equal(updated.launcher.retryStartup(), true);
    const last = launch('b'.repeat(24), updated.visits[0]);
    assert.equal(await last.launcher.ready(), true);
    assert.equal(last.launcher.retryStartup(), false);
    assert.deepEqual(last.visits, []);
});

test('a failed engine load bypasses the cached binary on retry', async () => {
    const first = launch(version);
    assert.equal(await first.launcher.ready(), true);
    assert.equal(first.launcher.retryStartup(), true);
    const retry = launch(version, first.visits[0]);
    assert.equal(await retry.launcher.ready(), true);
    await retry.launcher.fetchWasm('kyschess.wasm.gz');
    assert.deepEqual(retry.requests.at(-1), [files['kyschess.wasm.gz'], 'reload']);
    assert.equal(retry.integrity.at(-1), 'sha256-engine+/=');
    assert.equal(retry.launcher.retryStartup(), false);
});

test('streaming startup verifies the compressed engine before instantiating a valid module', async () => {
    const engine = answer => gzipSync(Buffer.from(
        '0061736d010000000105016000017f03020100070a0106616e7377657200000a0601040041' + answer + '0b', 'hex'));
    const expected = engine('2a');
    const name = 'kyschess.wasm.gz';
    const hash = createHash('sha256').update(expected).digest('base64');
    let binary = engine('2b');
    let instances = 0;
    const scripts = ['offline.js', 'wasm-loader.js'].map(file =>
        fs.readFileSync(new URL(file, import.meta.url), 'utf8'));
    const {loadGzipWasm, createLauncher} = vm.runInNewContext(
        [...scripts, source, '({loadGzipWasm, createLauncher})'].join('\n'), {
            URL, AbortController, setTimeout, clearTimeout, Response, TransformStream, DecompressionStream, btoa, crypto: webcrypto,
            location: {href: page}, window: new EventTarget(),
            fetch: async url => url === 'kys-version.json' ? Response.json(version) : new Response(binary),
            WebAssembly: {
                compileStreaming: WebAssembly.compileStreaming,
                instantiate(...args) { ++instances; return WebAssembly.instantiate(...args); },
            },
        });
    const launcher = createLauncher(version, {[name]: name + '?v=' + encodeURIComponent(hash)});
    const load = () => loadGzipWasm(name, {}, {fetchAsset: launcher.fetchWasm, verifyWasm: launcher.verifyWasm});
    await assert.rejects(load(), {name: 'IntegrityError'});
    assert.equal(instances, 0);
    binary = expected;
    assert.equal((await load()).instance.exports.answer(), 42);
    assert.equal(instances, 1);
});

test('unavailable or invalid version metadata leaves the offline launcher usable', async () => {
    for (const current of [null, 'invalid', version]) {
        const {launcher, visits} = launch(current);
        assert.equal(await launcher.ready(), true);
        assert.equal(launcher.url('sprite-worker.js'), files['sprite-worker.js']);
        assert.deepEqual(visits, []);
    }
});

test('all failed scripts are fetched afresh before one retry, then report the file', async () => {
    const first = launch(version);
    first.failScript('saves.js');
    first.failScript();
    assert.equal(await first.launcher.ready(), false);
    assert.match(first.requests[1][0], /saves\.js\?v=/);
    assert.match(first.requests[2][0], /kyschess\.js\?v=/);
    assert.deepEqual(first.requests.slice(1).map(r => r[1]), ['reload', 'reload']);
    assert.equal(first.visits.length, 0);
    await first.listeners.load();
    assert.equal(first.visits.length, 1);
    const retry = launch(version, first.visits[0]);
    retry.failScript();
    assert.equal(await retry.launcher.ready(), false);
    assert.match(retry.status.textContent, /kyschess\.js/);
    assert.deepEqual(retry.visits, []);
});
