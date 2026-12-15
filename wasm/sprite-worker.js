// Emscripten --pre-js. Runs sprite decoding off the main Asyncify thread
// and transfers packed RGBA + metadata results back to the loader.
const ready = new Promise(resolve => { Module.onRuntimeInitialized = resolve; });
Module.onAbort = reason => postMessage({fatal: String(reason || 'Sprite worker aborted')});

Module.kysSendSprite = (id, header, headerSize, pixels, pitch, rowBytes, rows, alpha, alphaBytes) => {
    const maskOffset = headerSize + rows * rowBytes;
    const out = new Uint8Array(maskOffset + alphaBytes);
    out.set(HEAPU8.subarray(header, header + headerSize));
    if (pitch === rowBytes) {
        out.set(HEAPU8.subarray(pixels, pixels + rows * rowBytes), headerSize);
    } else {
        for (let y = 0; y < rows; ++y) {
            const src = pixels + y * pitch;
            out.set(HEAPU8.subarray(src, src + rowBytes), headerSize + y * rowBytes);
        }
    }
    if (alphaBytes) out.set(HEAPU8.subarray(alpha, alpha + alphaBytes), maskOffset);
    postMessage({id, result: out.buffer}, [out.buffer]);
};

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
        const status = _decode_sprite(id, ptr, bytes.length);
        if (status === 0) postMessage({id, result: null});
        else if (status < 0) postMessage({id, result: undefined});
    } catch (error) {
        postMessage({fatal: String(error)});
    } finally {
        _free(ptr);
    }
};
