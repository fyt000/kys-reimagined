import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const loaderCode = fs.readFileSync(new URL('./sprite-loader.js', import.meta.url), 'utf8');
const workerCode = fs.readFileSync(new URL('./sprite-worker.js', import.meta.url), 'utf8');

function createLoaderFixture({createWorker, withGlobalWorker = false, cores = 2, globals = {}} = {}) {
    const warnings = [];
    const context = {
        ...globals,
        navigator: {hardwareConcurrency: cores},
        console: {warn: (...args) => warnings.push(args)}
    };
    if (withGlobalWorker) {
        context.Worker = function FakeGlobalWorker() {
            return createWorker();
        };
    }
    const factory = vm.runInNewContext(loaderCode + '\ncreateSpriteLoader;', context);
    const loader = createWorker && !withGlobalWorker ? factory(createWorker) : factory();
    // Fake jobs default to one pixel of RGBA output.
    const submit = loader.submit;
    loader.submit = (heap, ptr, size, estimate = 4, parts = []) => submit(heap, ptr, size, parts, estimate);
    return {loader, warnings};
}

function makeFakeWorker() {
    const posted = [];
    return {
        posted,
        terminated: false,
        terminate() { this.terminated = true; },
        postMessage(data, transfer) {
            posted.push({data, transfer});
        },
        reply(data) {
            this.onmessage?.({data});
        },
        fail(message = 'boom') {
            this.onerror?.({message});
        },
        messageError() {
            this.onmessageerror?.({});
        }
    };
}

test('lazily launches one worker, transfers copied buffers, and returns decoded bytes', () => {
    const workers = [];
    const {loader} = createLoaderFixture({
        createWorker: () => {
            const worker = makeFakeWorker();
            workers.push(worker);
            return worker;
        }
    });

    assert.ok(loader.capacity() > 0);
    assert.equal(workers.length, 0);

    const heap = new Uint8Array(64);
    heap.set([10, 20, 30, 40], 8);
    const id1 = loader.submit(heap, 8, 4);
    const id2 = loader.submit(heap, 8, 2);

    assert.equal(workers.length, 1);
    assert.ok(id1 > 0 && id2 > 0 && id1 !== id2);
    assert.equal(loader.nextReady(), 0);

    const [{data: msg1, transfer: tr1}] = workers[0].posted;
    assert.equal(msg1.id, id1);
    assert.notEqual(msg1.payload, heap.buffer);
    assert.deepEqual(Array.from(new Uint8Array(msg1.payload)), [10, 20, 30, 40]);
    assert.equal(tr1.length, 1);
    assert.equal(tr1[0], msg1.payload);

    const out = Uint8Array.from([1, 2, 3, 4, 5]).buffer;
    workers[0].reply({id: id1, result: out});
    assert.equal(loader.nextReady(), id1);
    assert.equal(loader.resultSize(id1), 5);

    const dst = new Uint8Array(16);
    loader.copy(id1, dst, 4, 0, 2);
    loader.copy(id1, dst, 6, 2, 3);
    loader.cancel(id1);
    assert.deepEqual(Array.from(dst.subarray(4, 9)), [1, 2, 3, 4, 5]);
    assert.equal(loader.nextReady(), 0);

    workers[0].reply({id: id2, result: null});
    assert.equal(loader.nextReady(), id2);
    assert.equal(loader.resultSize(id2), 0);
    loader.cancel(id2);
});

test('gathers noncontiguous candidates into a transferable request with unaligned lengths', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    const heap = Uint8Array.from([0, 12, 13, 0, 21, 22, 0, 31, 32, 33]);
    loader.submit(heap, 1, 2, 4, [7, 3, 4, 2, 0, 0]);
    heap.fill(0);
    assert.deepEqual([...new Uint8Array(worker.posted[0].data.payload)],
        [12, 13, 3, 0, 0, 0, 31, 32, 33, 2, 0, 0, 0, 21, 22, 0, 0, 0, 0]);
});

test('cancel discards late results and clears unread completed results', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    const heap = Uint8Array.from([1, 2, 3]);

    const id1 = loader.submit(heap, 0, 3);
    const id2 = loader.submit(heap, 0, 3);

    loader.cancel(id1);
    worker.reply({id: id1, result: Uint8Array.from([9, 9]).buffer});
    assert.equal(loader.nextReady(), 0);

    worker.reply({id: id2, result: Uint8Array.from([7, 8]).buffer});
    assert.equal(loader.resultSize(id2), 2);
    loader.cancel(id2);
    assert.equal(loader.nextReady(), 0);
});

test('unavailable when Worker is unsupported or constructor throws', () => {
    const {loader: unsupported} = createLoaderFixture();
    assert.equal(unsupported.capacity(), 0);
    assert.equal(unsupported.submit(new Uint8Array(4), 0, 4), 0);

    const {loader: throwing, warnings} = createLoaderFixture({
        createWorker: () => { throw new Error('CSP blocked'); }
    });
    assert.ok(throwing.capacity() > 0);
    const failed = throwing.submit(new Uint8Array(4), 0, 4);
    assert.equal(throwing.nextReady(), failed);
    assert.equal(throwing.resultSize(failed), -1);
    assert.equal(throwing.capacity(), 0);
    assert.equal(warnings.length, 1);
});

test('worker crash unblocks all inflight jobs and disables worker for future submits', () => {
    const worker = makeFakeWorker();
    const {loader, warnings} = createLoaderFixture({createWorker: () => worker});
    const heap = Uint8Array.from([1, 2, 3, 4]);

    const id1 = loader.submit(heap, 0, 4);
    const id2 = loader.submit(heap, 0, 4);
    assert.equal(loader.nextReady(), 0);

    worker.fail('Script load failed');
    assert.equal(worker.terminated, true);
    assert.equal(loader.capacity(), 0);
    assert.equal(loader.nextReady(), id1);
    assert.equal(loader.nextReady(), id2);
    assert.equal(loader.resultSize(id1), -1);
    assert.equal(loader.resultSize(id2), -1);
    assert.equal(loader.submit(heap, 0, 4), 0);
    assert.equal(warnings.length, 1);
});

test('fatal worker message and messageerror fail cleanly without hanging', () => {
    const worker1 = makeFakeWorker();
    const {loader: l1} = createLoaderFixture({createWorker: () => worker1});
    const id1 = l1.submit(new Uint8Array([5]), 0, 1);
    worker1.reply({fatal: 'WASM OOM'});
    assert.equal(worker1.terminated, true);
    assert.equal(l1.capacity(), 0);
    assert.equal(l1.nextReady(), id1);
    assert.equal(l1.resultSize(id1), -1);

    const worker2 = makeFakeWorker();
    const {loader: l2} = createLoaderFixture({createWorker: () => worker2});
    const id2 = l2.submit(new Uint8Array([5]), 0, 1);
    worker2.messageError();
    assert.equal(worker2.terminated, true);
    assert.equal(l2.capacity(), 0);
    assert.equal(l2.nextReady(), id2);
    assert.equal(l2.resultSize(id2), -1);
});

test('expands under load and balances outstanding work within the core limit', () => {
    for (const [cores, limit] of [[1, 1], [2, 1], [3, 2], [7, 2], [8, 4], [16, 4]]) {
        const workers = [];
        const {loader} = createLoaderFixture({cores, createWorker() {
            const worker = makeFakeWorker();
            workers.push(worker);
            return worker;
        }});
        const submit = () => loader.submit(Uint8Array.of(1), 0, 1);
        loader.enableParallelism();
        for (let i = 0; i < 4; ++i) submit();
        assert.equal(workers.length, 1);
        const window = {1: 30, 2: 36, 4: 48}[limit];
        assert.equal(loader.capacity(), 2 * window);
        for (let i = 4; i < window; ++i) submit();
        assert.equal(workers.length, limit);
        for (const worker of workers) assert.equal(worker.posted.length, window / limit);
        const last = workers.at(-1);
        const id = last.posted[0].data.id;
        last.reply({id, result: Uint8Array.of(7).buffer});
        assert.equal(loader.nextReady(), id);
        const newId = submit();
        assert.equal(last.posted.at(-1).data.id, newId);
    }
});

test('a full pixel budget defers worker creation until another request fits', () => {
    const workers = [];
    const {loader} = createLoaderFixture({cores: 8, createWorker() {
        const worker = makeFakeWorker();
        workers.push(worker);
        return worker;
    }});
    loader.enableParallelism();
    const submit = () => loader.submit(Uint8Array.of(1), 0, 1, 6 * 1024 * 1024);
    const ids = Array.from({length: 5}, submit);
    assert.equal(workers.length, 1);
    assert.equal(workers[0].posted.length, 4);
    workers[0].reply({id: ids[0], result: new ArrayBuffer(4)});
    assert.equal(workers[0].posted.length, 4);
    loader.cancel(ids[0]);
    assert.equal(workers[0].posted.at(-1).data.id, ids[4]);
});

test('a synchronous transfer failure releases reservations and drains the encoded queue', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    const submit = () => loader.submit(Uint8Array.of(1), 0, 1, 0);
    const ids = Array.from({length: 3}, submit);
    worker.postMessage = () => { throw new Error('transfer failed'); };
    worker.reply({id: ids[0], result: null});
    assert.equal(worker.terminated, true);
    assert.equal(loader.capacity(), 0);
    for (const id of ids) {
        assert.equal(loader.nextReady(), id);
        assert.equal(loader.resultSize(id), id === ids[0] ? 0 : -1);
        loader.cancel(id);
    }
    assert.equal(loader.nextReady(), 0);
});

test('a worker takes queued input before the UI drains a decoded result', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    loader.enableParallelism();
    const heap = Uint8Array.of(5);
    const ids = Array.from({length: loader.capacity()}, () => loader.submit(heap, 0, 1));
    assert.equal(worker.posted.length, 30);
    loader.cancel(ids[30]);
    heap[0] = 10;
    worker.reply({id: ids[4], result: Uint8Array.of(7).buffer});
    assert.equal(worker.posted.length, 31);
    const next = worker.posted.at(-1).data;
    assert.equal(next.id, ids[31]);
    assert.equal(new Uint8Array(next.payload)[0], 5);
    assert.equal(loader.nextReady(), ids[4]);
    assert.equal(loader.resultSize(ids[4]), 1);
});

test('in-flight and delivered bytes share a budget until the UI releases the result', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    const budget = 6 * 1024 * 1024;
    const submit = bytes => loader.submit(Uint8Array.of(1), 0, 1, bytes);
    const first = submit(budget);
    const small = submit(10);
    const last = submit(budget - 10);
    assert.equal(worker.posted.length, 1);
    // A smaller actual surface releases the difference immediately.
    worker.reply({id: first, result: new ArrayBuffer(4)});
    assert.equal(worker.posted.length, 2);
    assert.equal(worker.posted.at(-1).data.id, small);
    assert.equal(loader.nextReady(), first);
    assert.equal(worker.posted.length, 2);
    loader.cancel(first);
    assert.equal(worker.posted.at(-1).data.id, last);
    worker.reply({id: last, result: null});
    worker.reply({id: small, result: null});
    assert.equal(loader.nextReady(), last);
    assert.equal(loader.nextReady(), small);
});

test('unknown and oversized sprites progress alone, including cancellation in flight', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    const submit = bytes => loader.submit(Uint8Array.of(1), 0, 1, bytes);
    const first = submit(0);
    const big = submit(32 * 1024 * 1024);
    const next = submit(1);
    loader.cancel(first);
    assert.equal(worker.posted.length, 1);
    worker.reply({id: first, result: Uint8Array.of(5).buffer});
    assert.equal(worker.posted.length, 2);
    assert.equal(worker.posted.at(-1).data.id, big);
    worker.reply({id: big, result: null});
    assert.equal(worker.posted.at(-1).data.id, next);
    assert.equal(loader.nextReady(), big);
});

test('a final worker crash returns queued and dispatched requests to synchronous fallback', () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({createWorker: () => worker});
    loader.enableParallelism();
    const ids = Array.from({length: 40}, () => loader.submit(Uint8Array.of(1), 0, 1));
    assert.equal(worker.posted.length, 30);
    worker.fail();
    assert.equal(loader.capacity(), 0);
    for (const id of ids) {
        assert.equal(loader.nextReady(), id);
        assert.equal(loader.resultSize(id), -1);
    }
    assert.equal(loader.nextReady(), 0);
});

test('a crashed worker leaves healthy workers and already completed results intact', () => {
    const workers = [makeFakeWorker(), makeFakeWorker()];
    let index = 0;
    const {loader} = createLoaderFixture({cores: 4, createWorker: () => workers[index++]});
    loader.enableParallelism();
    const submit = () => loader.submit(Uint8Array.of(1), 0, 1);
    const ids = Array.from({length: 8}, submit);
    workers[1].reply({id: ids[4], result: Uint8Array.of(5).buffer});
    loader.cancel(ids[6]);
    workers[1].fail();
    assert.equal(loader.capacity(), 60);
    assert.equal(loader.nextReady(), ids[4]);
    assert.equal(loader.resultSize(ids[4]), 1);
    assert.equal(loader.nextReady(), ids[5]);
    assert.equal(loader.resultSize(ids[5]), -1);
    assert.equal(loader.nextReady(), ids[7]);
    assert.equal(loader.nextReady(), 0);
    const next = submit();
    assert.equal(workers[0].posted.at(-1).data.id, next);
    assert.equal(index, 2);
});

test('downloads the decoder once, including when a job is cancelled during startup', async () => {
    let downloads = 0;
    const urls = [];
    const revoked = [];
    const workers = [];
    const {loader} = createLoaderFixture({cores: 8, globals: {
        Worker: function(url) {
            urls.push(url);
            const member = makeFakeWorker();
            workers.push(member);
            return member;
        },
        Blob,
        URL: {createObjectURL: () => 'blob:shared', revokeObjectURL: url => revoked.push(url)},
        async fetch() {
            ++downloads;
            return {ok: true, arrayBuffer: async () => new ArrayBuffer(10)};
        }
    }});
    const submit = () => loader.submit(Uint8Array.of(1), 0, 1);
    assert.equal(downloads, 0);
    const cancelled = submit();
    loader.cancel(cancelled);
    for (let i = 0; i < 24; ++i) submit();
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(workers.length, 1);
    assert.equal(loader.capacity(), 12);
    assert.equal(workers[0].posted.length, 12);
    for (const {data} of workers[0].posted) workers[0].reply({id: data.id, result: null});
    assert.equal(workers[0].posted.length, 24);
    assert.deepEqual(revoked, []);
    loader.enableParallelism();
    for (let i = 0; i < 24; ++i) submit();
    assert.equal(downloads, 1);
    assert.deepEqual(urls, Array(4).fill('blob:shared'));
    workers[3].reply({id: workers[3].posted[0].data.id, result: null});
    workers[1].reply({id: workers[1].posted[0].data.id, result: null});
    assert.deepEqual(revoked, []);
    workers[2].reply({id: workers[2].posted[0].data.id, result: null});
    assert.deepEqual(revoked, ['blob:shared']);
    submit();
    assert.equal(downloads, 1);
});

test('a blocked blob URL falls back to a single same-origin worker', async () => {
    const worker = makeFakeWorker();
    const {loader} = createLoaderFixture({cores: 8, globals: {
        Worker: function(url) {
            if (url !== 'sprite-worker.js') throw new Error('Blob workers blocked');
            return worker;
        },
        Blob,
        URL: {createObjectURL: () => 'blob:script', revokeObjectURL() {}},
        fetch: async () => ({ok: true, arrayBuffer: async () => new ArrayBuffer(10)})
    }});
    loader.enableParallelism();
    for (let i = 0; i < 10; ++i) loader.submit(Uint8Array.of(1), 0, 1);
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(worker.posted.length, 10);
    assert.ok(loader.capacity() > 0);
});

test('sprite-worker pre-js queues until ready, transfers result, and reports abort as fatal', async () => {
    const heap = new Uint8Array(256);
    const posted = [];
    const freed = [];
    const Module = {};
    const self = {};

    const ctx = {
        Module,
        self,
        HEAPU8: heap,
        postMessage(data, transfer) { posted.push({data, transfer}); },
        _malloc(size) { return size > 100 ? 0 : 16; },
        _free(ptr) { freed.push(ptr); },
        _decode_sprite(id, ptr, size) {
            if (heap[ptr] === 0xff) return 0;
            heap.set([42, 43, 99, 44, 99, 45, 46], 128);
            Module.kysSendSprite(id, 128, 1, 129, 2, 1, 2, 133, 2);
            return 1;
        }
    };
    vm.runInNewContext(workerCode, ctx);

    const p1 = self.onmessage({data: {id: 1, payload: Uint8Array.from([1, 2]).buffer}});
    const p2 = self.onmessage({data: {id: 2, payload: Uint8Array.from([0xff]).buffer}});
    const p3 = self.onmessage({data: {id: 3, payload: new Uint8Array(120).buffer}});
    assert.equal(posted.length, 0);

    Module.onRuntimeInitialized();
    await Promise.all([p1, p2, p3]);

    assert.equal(posted.length, 3);
    assert.equal(posted[0].data.id, 1);
    assert.deepEqual(Array.from(new Uint8Array(posted[0].data.result)), [42, 43, 44, 45, 46]);
    assert.equal(posted[0].transfer.length, 1);
    assert.equal(posted[0].transfer[0], posted[0].data.result);
    assert.deepEqual({...posted[1].data}, {id: 2, result: null});
    assert.deepEqual({...posted[2].data}, {id: 3, result: null});
    assert.deepEqual(freed, [16, 16]);

    ctx._decode_sprite = () => { throw new Error('decode trap'); };
    await self.onmessage({data: {id: 4, payload: Uint8Array.of(1).buffer}});
    assert.deepEqual(freed, [16, 16, 16]);
    assert.match(posted[3].data.fatal, /decode trap/);

    Module.onAbort('Out of memory');
    assert.equal(posted.length, 5);
    assert.deepEqual({...posted[4].data}, {fatal: 'Out of memory'});
});
