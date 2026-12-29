import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('./saves.js', import.meta.url), 'utf8');
const tick = () => new Promise(resolve => setImmediate(resolve));

async function fixture(readError = null, kysLauncher) {
    const calls = [];
    const files = new Map();
    const elements = {};
    const module = {canvas: {focus() {}}, kysOpenExternalSaveDialog(...args) { module.dialog = args; }};
    const {createSaveStorage, bindRecovery} = vm.runInNewContext(source + '\n({createSaveStorage, bindRecovery})', {
        setTimeout, clearTimeout, kysLauncher, console: {error() {}},
        document: {getElementById(id) {
            return elements[id] ??= {hidden: true, style: {}, classList: {add() {}}, focus() {}};
        }},
        location: {reload() { module.reloaded = true; }},
    });
    const recovery = bindRecovery(module);
    const storage = module.kysSaves = createSaveStorage({
        syncfs(populate, done) { calls.push({populate, done}); },
        readFile(path) { return files.get(path); },
    }, recovery.storageChanged);
    const restoring = storage.restore();
    assert.equal(calls[0].populate, true);
    calls.shift().done(readError);
    await restoring;
    return {calls, files, storage, recovery, module, elements};
}

test('serializes syncfs and holds reload through queued saves and settings', async () => {
    const {calls, files, storage, recovery, module, elements} = await fixture();
    storage.flush();
    files.set('/persist/4.json', 'first');
    storage.flush('/persist/4.json');
    files.set('/persist/recovery.json', 'newest');
    storage.flush('/persist/recovery.json');
    storage.flush();
    assert.equal(calls.length, 1);
    assert.equal(calls[0].populate, false);
    recovery.failedLoad('載入失敗', 'map');
    const reload = elements['recovery-action'].onclick();
    calls.shift().done();
    await tick();
    assert.equal(calls.length, 1);
    assert.ok(!module.reloaded);
    assert.equal(storage.payload, 'newest');
    calls.shift().done();
    await reload;
    assert.equal(module.reloaded, true);
    assert.equal(calls.length, 0);
});

test('an unreadable database is never overwritten, but a new save is exportable', async () => {
    const {calls, files, storage, module, elements} = await fixture(new Error('read'));
    assert.equal(elements['export-recovery'].hidden, true);
    await elements['recovery-action'].onclick();
    files.set('auto', 'new');
    storage.flush('auto');
    files.clear();
    assert.equal(calls.length, 0);
    assert.equal(elements.recovery.hidden, false);
    elements['export-recovery'].onclick();
    assert.equal(module.dialog[1], 'new');
    assert.equal(module.dialog[2], false);
});

test('a save error and terminal asset failure share one detached snapshot in either order', async () => {
    for (const before of [true, false]) {
        const {storage, files, recovery, calls, module, elements} = await fixture();
        files.set('auto', '{"round":2}');
        storage.flush('auto');
        files.clear();
        if (before) recovery.failedLoad('讀取失敗', 'fight');
        calls.shift().done(new Error('quota'));
        await tick();
        assert.equal(calls.length, 0);
        assert.equal(elements['export-recovery'].hidden, false);
        elements['export-recovery'].onclick();
        assert.equal(module.dialog[1], '{"round":2}');
        if (!before) {
            await elements['recovery-action'].onclick();
            assert.equal(elements.recovery.hidden, true);
            recovery.failedLoad('讀取失敗', 'fight');
        }
        assert.equal(elements['recovery-title'].textContent, '讀取失敗');
        assert.equal(elements['recovery-detail'].textContent, 'fight');
        assert.match(elements['recovery-status'].textContent, /匯出/);
        assert.equal(elements.recovery.hidden, false);
        assert.equal(elements['export-recovery'].hidden, false);
    }
});

test('failed file writes preserve JSON until another actual save succeeds', async () => {
    const {storage, calls, files, elements} = await fixture();
    storage.writeFailed('fallback');
    storage.flush();
    calls.shift().done();
    await tick();
    assert.ok(storage.warning);
    assert.equal(storage.payload, 'fallback');
    files.set('auto', 'fresh');
    storage.flush('auto');
    calls.shift().done();
    await tick();
    assert.equal(storage.warning, '');
    assert.equal(elements.recovery.hidden, true);
    storage.forget();
    assert.equal(storage.payload, '');
});

test('a late failure pauses a hosted refresh until explicit reload', async () => {
    let refreshes = 0;
    const {storage, calls, files, recovery, elements, module} = await fixture(null, {refresh() { ++refreshes; }});
    files.set('recovery', 'new');
    storage.flush('recovery');
    recovery.failedLoad('讀取失敗', 'fight');
    const action = elements['recovery-action'];
    const pending = action.onclick();
    assert.equal(action.disabled, true);
    calls.shift().done(new Error('quota'));
    await pending;
    assert.ok(!module.reloaded);
    assert.equal(refreshes, 0);
    assert.equal(action.disabled, false);
    assert.match(action.textContent, /仍要/);
    await action.onclick();
    assert.equal(refreshes, 1);
});

test('a stalled flush leaves the player able to export and reload', async () => {
    const {storage, files, elements} = await fixture();
    files.set('auto', 'stalled');
    storage.flush('auto');
    assert.equal(await storage.beforeReload(1), false);
    assert.match(storage.warning, /尚未確認/);
    assert.equal(elements['export-recovery'].hidden, false);
});
