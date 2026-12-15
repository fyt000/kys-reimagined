// Lazily launches one dedicated sprite-decode Worker and queues transferable
// decode jobs without blocking the main WASM thread.
function createSpriteLoader(createWorker) {
    let spawn = createWorker || (typeof Worker !== 'undefined' ? () => new Worker('sprite-worker.js') : null);
    let worker = null;
    let nextId = 1;
    // A pending job holds undefined. A reply replaces it with an ArrayBuffer or null.
    const jobs = new Map();

    function failWorker(error) {
        spawn = null;
        if (worker) {
            worker.onmessage = null;
            worker.onerror = null;
            worker.onmessageerror = null;
            worker.terminate();
            worker = null;
        }
        for (const [id, result] of jobs) {
            if (result === undefined) jobs.set(id, null);
        }
        if (error) console.warn('Sprite worker unavailable, falling back to sync decode', error);
    }

    function ensureWorker() {
        if (!spawn) return null;
        if (worker) return worker;
        try {
            worker = spawn();
            worker.onmessage = ({data}) => {
                if (!data) return;
                if (data.fatal) {
                    failWorker(data.fatal);
                    return;
                }
                const {id, result} = data;
                if (jobs.has(id)) jobs.set(id, result ?? null);
            };
            worker.onerror = event => {
                failWorker(event?.message || event || 'Worker error');
            };
            worker.onmessageerror = event => {
                failWorker(event || 'Worker message error');
            };
            return worker;
        } catch (error) {
            failWorker(error);
            return null;
        }
    }

    function available() {
        return !!spawn;
    }

    function submit(heap, ptr, size) {
        const w = ensureWorker();
        if (!w) return 0;
        const id = nextId;
        nextId = nextId >= 0x7fffffff ? 1 : nextId + 1;
        const copy = heap.slice(ptr, ptr + size);
        jobs.set(id, undefined);
        try {
            w.postMessage({id, payload: copy.buffer}, [copy.buffer]);
        } catch (error) {
            jobs.delete(id);
            failWorker(error);
            return 0;
        }
        return id;
    }

    function pollSize(id) {
        const result = jobs.get(id);
        if (result === undefined && jobs.has(id)) return -1;
        return result?.byteLength ?? 0;
    }

    function take(id, heap, ptr) {
        const buf = jobs.get(id);
        jobs.delete(id);
        if (!buf) return 0;
        heap.set(new Uint8Array(buf), ptr);
        return buf.byteLength;
    }

    function cancel(id) {
        jobs.delete(id);
    }

    return {available, submit, pollSize, take, cancel};
}
