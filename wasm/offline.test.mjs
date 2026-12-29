import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash, webcrypto} from 'node:crypto';
import fs from 'node:fs';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('./offline.js', import.meta.url), 'utf8');
const open = vm.runInNewContext(source + '\nopenGamePack', {
    Response, TextEncoder, crypto: webcrypto, btoa, Blob,
});
const hash = bytes => createHash('sha256').update(bytes).digest('base64');
const manifest = {
    files: ['/game/音樂.bin', '/game/picture.webp'],
    hashes: [hash('one'), hash('second')],
    sizes: [3, 6],
};

function pack(index = '[2,9]', data = 'XXoneYYYYsecond') {
    const trailer = hash(manifest.hashes.join('')) + String(index.length).padStart(8, '0') + 'KYS1';
    return new Blob([data, index, trailer]);
}

test('only reads the index, trailer and requested bytes, with no network fallback', async () => {
    const blob = pack();
    const reads = [];
    const {fetch: read} = await open({
        size: blob.size,
        slice(...args) {
            reads.push(args);
            return blob.slice(...args);
        },
    }, manifest);
    assert.deepEqual(reads, [[-56], [15, 20]]);
    const file = await read('kys/game/picture.webp');
    assert.equal(await file.text(), 'second');
    assert.equal(file.headers.get('content-length'), '6');
    assert.deepEqual(reads.at(-1), [9, 15]);
    assert.equal(await (await read('kys/game/音樂.bin')).text(), 'one');
    await assert.rejects(read('kys/game/missing'), /缺少/);
    await assert.rejects(read('kyschess.js'), /缺少/);
    assert.equal(reads.length, 4);
});

test('rejects wrong versions, truncated packs, corrupt indexes and changed slices', async () => {
    await assert.rejects(open(pack(), {...manifest, hashes: [hash('x'), hash('second')]}), /版本不符/);
    await assert.rejects(open(pack().slice(0, -1), manifest), /ZIP/);
    for (const bad of ['[2]', '[9,2]', '[2,3]', '[2,20]', '[-1,9]', 'null', '[1,x]']) {
        await assert.rejects(open(pack(bad), manifest), /索引/);
    }
    const {fetch: read} = await open(pack(undefined, 'XXoneYYYYbroken'), manifest);
    assert.equal(await (await read('kys/game/音樂.bin')).text(), 'one');
    await assert.rejects(read('kys/game/picture.webp'), /無法讀取/);
});

test('a remembered copy retains the data and index without any Windows-only bytes', async () => {
    const combined = pack(undefined, 'XXoneYYYYsecondWINDOWS_ONLY');
    const {copy, index} = structuredClone((await open(combined, manifest)).copy());
    assert.equal(await copy.text(), 'XXoneYYYYsecond');
    const saved = await open(copy, manifest, index);
    assert.equal(await (await saved.fetch('kys/game/picture.webp')).text(), 'second');
    await assert.rejects(open(copy, manifest, {...index, hash: 'wrong'}), /版本不符/);
    await assert.rejects(open(copy.slice(0, -1), manifest, index), /索引/);
});

test('fixtures, online links and standalone start without touching the picker', async () => {
    for (const [pathname, search, kysStandalone] of [
        ['/kyschess.html', '?online'], ['/test.html', ''], ['/kyschess.html', '?offline', {}],
    ]) {
        const choose = vm.runInNewContext(source + '\nchooseGameSource', {
            URLSearchParams, location: {pathname, search}, kysStandalone,
        });
        assert.equal(await choose(manifest), undefined);
    }
});

async function launcher({picker, record, denied, userAgent = 'Desktop', standalone = false} = {}) {
    const ui = {};
    const records = [];
    const context = vm.createContext({
        URLSearchParams, Response, TextEncoder, crypto: webcrypto, btoa, Blob, setTimeout, clearTimeout,
        document: {getElementById(id) {
            return ui[id] ??= {hidden: true, classList: {add() {}, remove() {}}};
        }},
        location: {pathname: '/kys/kyschess', search: ''},
        navigator: {userAgent, standalone}, innerHeight: 800, showOpenFilePicker: picker,
        console: {warn() {}},
    });
    vm.runInContext(source, context);
    context.prepareOfflineLauncher = async () => {};
    context.launcherWorker = async () => {};
    context.gamePackRecord = async (operation, value) => {
        if (operation === 'get') return record;
        if (denied) throw new Error('storage denied');
        records.push([operation, value]);
    };
    const started = context.chooseGameSource(manifest);
    await new Promise(resolve => setImmediate(resolve));
    return {ui, records, started};
}

test('desktop picker remembers a validated read-only handle without copying', async () => {
    const handle = {getFile: async () => pack()};
    const {ui, records, started} = await launcher({picker: async () => [handle]});
    assert.equal(ui['game-source'].hidden, false);
    assert.equal(ui['apple-help'].hidden, true);
    assert.equal(ui['remember-pack'].checked, true);
    await ui['play-local'].onclick();
    assert.equal(records[0][1].handle, handle);
    assert.equal(records[0][1].copy, undefined);
    assert.ok((await started).fetch);
});

test('stored handles are opened only on click, requesting only read access if needed', async () => {
    for (const permission of ['granted', 'prompt']) {
        const calls = [];
        const handle = {
            queryPermission({mode}) { calls.push('query ' + mode); return permission; },
            requestPermission({mode}) { calls.push('request ' + mode); return 'granted'; },
            getFile() { calls.push('get'); return pack(); },
        };
        const {ui, started, records} = await launcher({record: {handle, name: 'release.zip'}});
        assert.equal(ui['recent-name'].textContent, 'release.zip');
        assert.deepEqual(calls, []);
        await ui['play-recent'].onclick();
        assert.deepEqual(calls, permission === 'granted' ? ['query read', 'get'] : ['query read', 'request read', 'get']);
        assert.ok((await started).fetch);
        assert.deepEqual(records, []);
    }
});

test('a stale, missing or inaccessible selection can be forgotten without blocking online play', async () => {
    for (const record of [
        {handle: {queryPermission: () => 'prompt', requestPermission: () => 'denied'}},
        {handle: {queryPermission: () => 'granted', getFile() { throw new DOMException('missing', 'NotFoundError'); }}},
        {copy: new Blob(['invalid'])},
    ]) {
        const {ui, records, started} = await launcher({record});
        await ui['play-recent'].onclick();
        assert.equal(ui['play-local'].disabled, false);
        assert.equal(ui['game-source'].hidden, false);
        assert.ok(ui['source-note'].textContent);
        await ui['forget-pack'].onclick();
        assert.equal(ui['last-pack'].hidden, true);
        assert.equal(records[0][0], 'delete');
        ui['play-online'].onclick();
        assert.equal(await started, undefined);
    }
});

test('file input copies require consent, validation and available storage', async () => {
    for (const mode of ['once', 'remember', 'bad', 'quota']) {
        const {ui, records, started} = await launcher({userAgent: 'iPhone', denied: mode === 'quota'});
        assert.equal(ui['apple-help'].open, true);
        assert.equal(ui['remember-pack'].checked, false);
        ui['remember-pack'].checked = mode !== 'once';
        ui['game-pack'].files = [mode === 'bad' ? new Blob(['bad']) : pack()];
        await ui['game-pack'].onchange();
        assert.equal(records.length, mode === 'remember' ? 1 : 0);
        if (mode === 'remember') {
            const next = await launcher({record: records[0][1]});
            await next.ui['play-recent'].onclick();
            assert.equal(await (await (await next.started).fetch('kys/game/音樂.bin')).text(), 'one');
            assert.deepEqual(next.records, []);
        }
        if (mode === 'bad') {
            assert.equal(ui['game-source'].hidden, false);
            continue;
        }
        if (mode === 'quota') {
            assert.match(ui['source-note'].textContent, /無法記住/);
            ui['play-local'].onclick();
        }
        assert.ok((await started).fetch);
    }
    const {ui} = await launcher({userAgent: 'iPad', standalone: true});
    assert.equal(ui['apple-help'].hidden, true);
});

test('an older controller must finish caching the selected build before promising offline play', async () => {
    const scope = 'https://example.test/kys/kyschess';
    let cached = false, updates = 0;
    const registration = {
        active: Object.assign(new EventTarget(), {state: 'activated'}),
        async update() { ++updates; },
    };
    const prepare = vm.runInNewContext(source + '\nprepareOfflineLauncher', {
        URL, location: new URL(scope + '?online'), kysLauncher: {version: 'new'},
        navigator: {serviceWorker: {
            controller: {scriptURL: 'https://example.test/kys/kys-sw.js'},
            getRegistration: async () => registration,
        }},
        caches: {async match(url, {cacheName}) {
            assert.equal(url, scope);
            assert.equal(cacheName, 'kys-shell:' + scope + ':new');
            return cached;
        }},
    });
    await assert.rejects(prepare(), /尚未保存/);
    assert.equal(updates, 1);
    const worker = registration.installing = Object.assign(new EventTarget(), {state: 'installing'});
    let ready = false;
    const promise = prepare().then(() => { ready = true; });
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(ready, false);
    cached = true;
    worker.state = 'installed';
    worker.dispatchEvent(new Event('statechange'));
    await promise;
    assert.equal(ready, true);
    registration.installing = null;
    await prepare();
    assert.equal(updates, 1);
});

test('worker caches only integrity-checked launcher files and handles only their GETs', async () => {
    const worker = fs.readFileSync(new URL('./offline-worker.js', import.meta.url), 'utf8');
    const scope = 'https://example.test/kys/kyschess';
    const handlers = {};
    const shell = {'kyschess.html': 'sha256-' + hash('html'), 'kyschess.wasm.gz?v=abc': 'sha256-' + hash('wasm')};
    const engine = scope + '.wasm.gz?v=abc';
    let online = true;
    const removed = [];
    let requests;
    vm.runInNewContext(worker, {
        URL, Request, revision: 'current', shell,
        async fetch(request, options) {
            assert.equal(options.cache, request.cache === 'reload' ? 'reload' : 'no-cache');
            if (!online) throw new Error('offline');
            if (request.url.endsWith('?redirect')) return {ok: false, type: 'opaqueredirect'};
            return {ok: true, url: request.url};
        },
        self: {
            registration: {scope}, location: {href: scope.replace('kyschess', 'kys-sw.js')},
            addEventListener(name, handler) { handlers[name] = handler; }, clients: {claim() {}},
        },
        caches: {
            open: async () => ({async addAll(batch) { requests = Array.from(batch); }}),
            keys: async () => ['unrelated', 'kys-shell:' + scope + ':old', 'kys-shell:' + scope + ':current'],
            delete: async name => removed.push(name),
            match: async (url, options) => {
                assert.equal(options.cacheName, 'kys-shell:' + scope + ':current');
                return url;
            },
        },
    });
    for (const event of ['install', 'activate']) {
        let work;
        handlers[event]({waitUntil(promise) { work = promise; }});
        await work;
    }
    assert.deepEqual(removed, ['kys-shell:' + scope + ':old']);
    assert.deepEqual(requests.map(r => r.integrity), Object.values(shell));
    assert.deepEqual(requests.map(r => r.cache), ['no-cache', 'force-cache']);
    assert.deepEqual(requests.map(r => r.url), [scope, engine]);
    function intercept(url, mode, method = 'GET', cache) {
        let answer;
        handlers.fetch({request: {url, method, mode, cache}, respondWith(value) { answer = value; }});
        return answer;
    }
    assert.equal((await intercept(scope + '?online', 'navigate')).url, scope + '?online');
    assert.equal((await intercept(scope + '?redirect', 'navigate')).type, 'opaqueredirect');
    assert.equal(await intercept(engine), engine);
    assert.equal((await intercept(engine, 'cors', 'GET', 'reload')).url, engine);
    assert.equal(intercept(scope + '.wasm.gz?v=next'), undefined);
    assert.equal(intercept(scope + '.wasm.gz'), undefined);
    online = false;
    assert.equal(await intercept(scope + '?offline', 'navigate'), scope);
    assert.equal(await intercept(engine, 'cors', 'GET', 'reload'), engine);
    assert.equal(intercept(scope, 'navigate', 'POST'), undefined);
    assert.equal(intercept('https://example.test/kys/kys/game/a.webp'), undefined);
});
