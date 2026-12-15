// No worker callback may re-enter the game's Asyncify stack. The SDL loop drains
// completed IDs and only copies pixels when the ordered batch consumes them.
function createSpriteLoader(createWorker) {
    let spawn = createWorker || (typeof Worker !== 'undefined' ? () => new Worker('sprite-worker.js') : null);
    let worker;
    const jobs = new Map();
    const ready = new Set();
    let nextId = 1;

    function complete(id, result) {
        const job = jobs.get(id);
        if (!job) return;
        job.result = result;
        ready.add(id);
    }

    function failWorker(error) {
        spawn = null;
        if (worker) {
            worker.onmessage = worker.onerror = worker.onmessageerror = null;
            worker.terminate();
        }
        for (const [id, job] of jobs) {
            if (!('result' in job)) complete(id, undefined);
        }
        console.warn('Sprite worker failed', error);
    }

    function submit(heap, ptr, size) {
        if (!spawn) return 0;
        const id = nextId;
        nextId = nextId >= 0x7fffffff ? 1 : nextId + 1;
        jobs.set(id, {});
        const payload = heap.slice(ptr, ptr + size).buffer;
        try {
            if (!worker) {
                worker = spawn();
                worker.onmessage = ({data}) => {
                    if (data?.fatal) return failWorker(data.fatal);
                    complete(data.id, data.result);
                };
                worker.onerror = worker.onmessageerror = event => failWorker(event?.message || event);
            }
            worker.postMessage({id, payload}, [payload]);
        } catch (error) {
            failWorker(error);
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

    function take(id, heap, ptr) {
        const {result} = jobs.get(id);
        cancel(id);
        heap.set(new Uint8Array(result), ptr);
        return result.byteLength;
    }

    function cancel(id) {
        ready.delete(id);
        jobs.delete(id);
    }

    return {available: () => !!spawn, submit, nextReady, resultSize, take, cancel};
}
