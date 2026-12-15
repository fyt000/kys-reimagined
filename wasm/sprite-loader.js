// Lazily launches one dedicated sprite-decode Worker and queues transferable
// decode jobs without blocking the main WASM thread.
function createSpriteLoader(createWorker) {
    const spawn = createWorker || (typeof Worker !== 'undefined' ? () => new Worker('sprite-worker.js') : null);
    let worker = null;
    let unavailable = !spawn;
    let nextId = 1;
    const inflight = new Set();
    const completed = new Map();

    function failWorker(error) {
        unavailable = true;
        if (worker) {
            worker.onmessage = null;
            worker.onerror = null;
            worker.onmessageerror = null;
            worker.terminate();
            worker = null;
        }
        for (const id of inflight) {
            completed.set(id, null);
        }
        inflight.clear();
        if (error) console.warn('Sprite worker unavailable, falling back to sync decode', error);
    }

    function ensureWorker() {
        if (unavailable) return null;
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
                if (!inflight.delete(id)) return;
                completed.set(id, result || null);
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
        return !unavailable;
    }

    function submit(heap, ptr, size) {
        const w = ensureWorker();
        if (!w) return 0;
        const id = nextId;
        nextId = nextId >= 0x7fffffff ? 1 : nextId + 1;
        const copy = heap.slice(ptr, ptr + size);
        inflight.add(id);
        try {
            w.postMessage({id, payload: copy.buffer}, [copy.buffer]);
        } catch (error) {
            inflight.delete(id);
            failWorker(error);
            return 0;
        }
        return id;
    }

    function pollSize(id) {
        if (!completed.has(id)) {
            return inflight.has(id) ? -1 : 0;
        }
        const buf = completed.get(id);
        return buf ? buf.byteLength : 0;
    }

    function take(id, heap, ptr) {
        const buf = completed.get(id);
        completed.delete(id);
        if (!buf) return 0;
        heap.set(new Uint8Array(buf), ptr);
        return buf.byteLength;
    }

    function cancel(id) {
        inflight.delete(id);
        completed.delete(id);
    }

    return {available, submit, pollSize, take, cancel};
}
