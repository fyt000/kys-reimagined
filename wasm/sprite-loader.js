// One download of the self-contained Emscripten script, independent WASM heaps.
// No worker callback may re-enter the game's Asyncify stack. The SDL loop drains
// completed IDs and only copies pixels as each result fits the frame budget.
function createSpriteLoader(createWorker, cores = globalThis.navigator?.hardwareConcurrency || 2) {
    const script = globalThis.kysLauncher?.url('sprite-worker.js') ?? 'sprite-worker.js';
    let limit = cores >= 8 ? 4 : cores > 2 ? 2 : 1;
    if (!createWorker && typeof Worker === 'undefined') limit = 0;
    let parallel = false;
    const workers = [];
    const starting = new Set();
    const bytesPerSlot = 512 * 1024;
    const jobs = new Map();
    const encoded = new Map();
    let reservedBytes = 0;
    const ready = new Set();
    let nextId = 1;
    let scriptUrl;
    let loading;

    function releaseScript() {
        if (!scriptUrl || starting.size) return;
        URL.revokeObjectURL(scriptUrl);
        scriptUrl = null;
    }

    function workerLimit() {
        return parallel ? limit : Math.min(limit, 1);
    }

    // Keep enough work to cover a browser frame even on a single worker.
    // After the title screen allow 30 / 36 / 48 active jobs on 1 / 2 / 4 workers.
    function activeWindow() {
        if (!limit) return 0;
        return parallel ? 24 + 6 * limit : 12;
    }

    // C++ bounds all live requests across scenes. Keep one additional
    // window of encoded input after the title screen. Worker replies can
    // refill the active window without waiting for another SDL iteration.
    function capacity() {
        return activeWindow() * (parallel ? 2 : 1);
    }

    function complete(id, result) {
        const job = jobs.get(id);
        if (!job) return; // Cancelled while the worker was decoding.
        job.result = result;
        reservedBytes += result?.byteLength ?? 0;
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
        for (const [id, estimate] of worker.pending) {
            reservedBytes -= estimate;
            complete(id, undefined);
        }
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
        worker.pending = new Map();
        worker.onmessage = ({data}) => {
            if (data?.fatal) return failed(data.fatal);
            // Workers can finish initialization in any order.
            if (starting.delete(worker) && workers.length === limit) releaseScript();
            if (!worker.pending.has(data.id)) return;
            reservedBytes -= worker.pending.get(data.id);
            worker.pending.delete(data.id);
            complete(data.id, data.result);
            pump();
        };
        function failed(error) {
            retire(worker, error);
            pump();
        }
        worker.onerror = worker.onmessageerror = event => failed(event?.message || event);
        workers.push(worker);
        return worker;
    }

    function pump() {
        if (loading) return;
        for (const [id, request] of encoded) {
            // Avoid starting another WASM heap for work that cannot run yet.
            // An oversized or unknown sprite can run alone to guarantee progress.
            const budget = activeWindow() * bytesPerSlot;
            const estimate = request.estimate || budget;
            if (workers.length && reservedBytes && reservedBytes + estimate > budget) return;
            let target;
            for (const worker of workers) {
                if (!target || worker.pending.size < target.pending.size) target = worker;
            }
            if (workers.length < workerLimit() && (!target || target.pending.size >= 4)) {
                try {
                    target = spawn();
                } catch (error) {
                    limit = workers.length;
                    releaseScript();
                    console.warn('Sprite worker unavailable', error);
                    // The remaining workers now have a smaller pixel budget.
                    if (limit) return pump();
                }
            }
            if (target && target.pending.size >= activeWindow() / workerLimit()) return;
            encoded.delete(id);
            if (!target) {
                complete(id, undefined);
                continue;
            }
            reservedBytes += estimate;
            target.pending.set(id, estimate);
            const {payload} = request;
            try {
                target.postMessage({id, payload}, [payload]);
            } catch (error) {
                retire(target, error);
            }
        }
    }

    function submit(heap, header, headerSize, parts, estimate) {
        if (!limit) return 0;
        let size = headerSize;
        for (let i = 1; i < parts.length; i += 2) size += 4 + parts[i];
        const packet = new Uint8Array(size);
        packet.set(heap.subarray(header, header + headerSize));
        const lengths = new DataView(packet.buffer);
        let offset = headerSize;
        for (let i = 0; i < parts.length; i += 2) {
            const address = parts[i], length = parts[i + 1];
            lengths.setUint32(offset, length, true);
            packet.set(heap.subarray(address, address + length), offset + 4);
            offset += 4 + length;
        }
        const id = nextId;
        nextId = nextId >= 0x7fffffff ? 1 : nextId + 1;
        jobs.set(id, {});
        encoded.set(id, {payload: packet.buffer, estimate});
        if (!createWorker && limit > 1 && !workers.length && !scriptUrl) {
            loading ??= fetch(script).then(async response => {
                if (!response.ok) throw new Error('Sprite worker HTTP ' + response.status);
                scriptUrl = URL.createObjectURL(new Blob([await response.arrayBuffer()], {type: 'text/javascript'}));
            }).catch(error => {
                limit = 1;
                console.warn('Could not share sprite script, using a single worker', error);
            }).then(() => {
                loading = null;
                pump();
            });
        }
        pump();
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
        // In-flight work still owns its reservation until its worker replies.
        reservedBytes -= jobs.get(id)?.result?.byteLength ?? 0;
        encoded.delete(id);
        ready.delete(id);
        jobs.delete(id);
        pump();
    }

    function enableParallelism() {
        parallel = true;
        pump();
    }

    return {capacity, enableParallelism, submit, nextReady, resultSize, copy, cancel};
}
