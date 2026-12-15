// Emscripten --pre-js. Runs sprite decoding off the main Asyncify thread
// and transfers packed RGBA + metadata results back to the loader.
let aborted = false;
const ready = new Promise((resolve, reject) => {
    Module.onRuntimeInitialized = resolve;
    Module.onAbort = reason => {
        aborted = true;
        reject(reason);
        postMessage({fatal: String(reason || 'Sprite worker aborted')});
    };
});

self.onmessage = async ({data}) => {
    const {id, payload} = data;
    try {
        await ready;
        if (aborted) return;
        const bytes = new Uint8Array(payload);
        if (!bytes.length) {
            postMessage({id, result: null});
            return;
        }
        const ptr = _malloc(bytes.length) >>> 0;
        if (!ptr) {
            postMessage({id, result: null});
            return;
        }
        HEAPU8.set(bytes, ptr);
        const size = _decode_sprite(ptr, bytes.length);
        _free(ptr);
        if (size <= 0) {
            postMessage({id, result: null});
            return;
        }
        const outPtr = _decode_sprite_result() >>> 0;
        const copy = HEAPU8.slice(outPtr, outPtr + size);
        postMessage({id, result: copy.buffer}, [copy.buffer]);
    } catch (error) {
        if (aborted) return;
        postMessage({id, result: null});
    }
};
