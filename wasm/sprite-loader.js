// One download of the self-contained Emscripten script, independent WASM heaps.
// No worker callback may re-enter the game's Asyncify stack. The SDL loop drains
// completed IDs and only copies pixels as each result fits the frame budget.
function createSpriteLoader(createWorker, cores = globalThis.navigator?.hardwareConcurrency || 2) {
    const script = 'sprite-worker.js';
    let limit = cores >= 8 ? 4 : cores > 2 ? 2 : 1;
    if (!createWorker && typeof Worker === 'undefined') limit = 0;
    let parallel = false;
    const workers = [];
    const starting = new Set();
    const jobs = new Map();
    const ready = new Set();
    let nextId = 1;
    let scriptUrl;
    let loading;

    function releaseScript() {
        if (!scriptUrl || starting.size) return;
        URL.revokeObjectURL(scriptUrl);
        scriptUrl = null;
    }

    function complete(id, result) {
        const job = jobs.get(id);
        if (!job) return; // Cancelled while the worker was decoding.
        job.result = result;
        ready.add(id);
    }

    function retire(worker, error) {
        worker.onmessage = worker.onerror = worker.onmessageerror = null;
        worker.terminate();
        workers.splice(workers.indexOf(worker), 1);
        starting.delete(worker);
        limit = workers.length;
        releaseScript();
        // Only requests stranded on this worker need the retained C++ source.
        for (const id of worker.pending) complete(id, undefined);
        console.warn('Sprite worker failed', error);
    }

    function spawn() {
        let worker;
        try {
            worker = createWorker ? createWorker() : new Worker(scriptUrl || script);
        } catch (error) {
            if (!scriptUrl || workers.length) throw error;
            // Some hosts only permit workers loaded directly from the same origin.
            releaseScript();
            limit = 1;
            worker = new Worker(script);
        }
        if (scriptUrl) starting.add(worker);
        worker.pending = new Set();
        worker.onmessage = ({data}) => {
            if (data?.fatal) return retire(worker, data.fatal);
            // Workers can finish initialization in any order.
            if (starting.delete(worker) && workers.length === limit) releaseScript();
            if (worker.pending.delete(data.id)) complete(data.id, data.result);
        };
        worker.onerror = worker.onmessageerror = event => retire(worker, event?.message || event);
        workers.push(worker);
        return worker;
    }

    function dispatch(id, payload) {
        if (!jobs.has(id)) return;
        let target;
        for (const worker of workers) {
            if (!target || worker.pending.size < target.pending.size) target = worker;
        }
        // Title art stays on one worker. Grow only with a backlog on every worker.
        if (workers.length < limit && (!target || (parallel && target.pending.size >= 4))) {
            try {
                target = spawn();
            } catch (error) {
                limit = workers.length;
                releaseScript();
                console.warn('Sprite worker unavailable', error);
            }
        }
        if (!target) return complete(id, undefined);
        target.pending.add(id);
        try {
            target.postMessage({id, payload}, [payload]);
        } catch (error) {
            retire(target, error);
        }
    }

    function submit(heap, ptr, size) {
        if (!limit) return 0;
        const id = nextId;
        nextId = nextId >= 0x7fffffff ? 1 : nextId + 1;
        jobs.set(id, {});
        const payload = heap.slice(ptr, ptr + size).buffer;
        if (!createWorker && limit > 1 && !workers.length) {
            loading ??= fetch(script).then(async response => {
                if (!response.ok) throw new Error('Sprite worker HTTP ' + response.status);
                scriptUrl = URL.createObjectURL(new Blob([await response.arrayBuffer()], {type: 'text/javascript'}));
            }).catch(error => {
                limit = 1;
                console.warn('Could not share sprite script, using a single worker', error);
            });
            loading.then(() => dispatch(id, payload));
        } else {
            dispatch(id, payload);
        }
        return id;
    }

    function nextReady() {
        const id = ready.values().next().value;
        if (id === undefined) return 0;
        ready.delete(id);
        return id;
    }

    // Negative means the worker failed. A decoder rejecting a file returns zero.
    function resultSize(id) {
        const {result} = jobs.get(id);
        return result === undefined ? -1 : result?.byteLength ?? 0;
    }

    // The consumer reads the header first, then copies directly into the final
    // SDL pixel rows and optional mask. The C++ job releases the buffer on exit.
    function copy(id, heap, ptr, offset, size) {
        heap.set(new Uint8Array(jobs.get(id).result, offset, size), ptr);
    }

    function cancel(id) {
        ready.delete(id);
        jobs.delete(id);
    }

    function enableParallelism() {
        parallel = true;
    }

    return {available: () => limit > 0, enableParallelism, submit, nextReady, resultSize, copy, cancel};
}
