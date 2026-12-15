// Emscripten --pre-js. This worker owns one bank, one sequence and four
// transferable output blocks. Returning a block is the only way to request more.
const ready = new Promise((resolve, reject) => {
    Module.onRuntimeInitialized = resolve;
    Module.onAbort = reject;
});
function fill(buffer) {
    const start = _render() >>> 2;
    new Float32Array(buffer).set(HEAPF32.subarray(start, start + buffer.byteLength / 4));
    postMessage(buffer, [buffer]);
}

self.onmessage = async ({data}) => {
    try {
        await ready;
        if (data instanceof ArrayBuffer) {
            fill(data);
            return;
        }
        const {bank, midi, rate} = data;
        const ptr = _malloc(bank.length + midi.length);
        if (!ptr) throw new Error('Not enough memory for the music bank');
        HEAPU8.set(bank, ptr);
        HEAPU8.set(midi, ptr + bank.length);
        const size = _prepare(ptr, bank.length, ptr + bank.length, midi.length, rate);
        _free(ptr);
        if (!size) throw new Error('Invalid MIDI or SF3');
        for (let i = 0; i < 4; ++i) fill(new ArrayBuffer(size));
    } catch (error) {
        postMessage({error: String(error)});
    }
};
