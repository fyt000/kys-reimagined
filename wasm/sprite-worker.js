// Emscripten --pre-js. Runs sprite decoding off the main Asyncify thread
// and transfers packed RGBA + metadata results back to the loader.
const ready = new Promise(resolve => { Module.onRuntimeInitialized = resolve; });
Module.onAbort = reason => postMessage({fatal: String(reason || 'Sprite worker aborted')});

self.onmessage = async ({data}) => {
    const {id, payload} = data;
    await ready;
    const bytes = new Uint8Array(payload);
    const ptr = _malloc(bytes.length) >>> 0;
    if (!ptr) {
        postMessage({id, result: null});
        return;
    }
    try {
        HEAPU8.set(bytes, ptr);
        const size = _decode_sprite(ptr, bytes.length);
        if (size <= 0) {
            postMessage({id, result: null});
            return;
        }
        const outPtr = _decode_sprite_result() >>> 0;
        const copy = HEAPU8.slice(outPtr, outPtr + size);
        postMessage({id, result: copy.buffer}, [copy.buffer]);
    } catch (error) {
        postMessage({fatal: String(error)});
    } finally {
        _free(ptr);
    }
};
