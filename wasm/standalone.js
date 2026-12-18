// Each inert script holds one file. Keep the archive encoded until the game
// opens a file, including subsequent reads after the lazy loader evicts it.
globalThis.kysStandalone = (() => {
    function bytes(path) {
        const entry = document.getElementById('asset:' + path);
        if (!entry) throw new Error('Missing embedded asset: ' + path);
        const encoded = entry.textContent;
        if (Uint8Array.fromBase64) return Uint8Array.fromBase64(encoded);
        const binary = atob(encoded);
        const data = new Uint8Array(binary.length);
        for (let i = 0; i < data.length; ++i) data[i] = binary.charCodeAt(i);
        return data;
    }

    function workerFactory(path) {
        let url;
        return () => {
            url ??= URL.createObjectURL(new Blob([bytes(path)], {type: 'text/javascript'}));
            return new Worker(url);
        };
    }

    return {
        async fetch(path) {
            const data = bytes(path);
            return new Response(data, {headers: {'Content-Length': data.length}});
        },
        musicWorker: workerFactory('music-worker.js'),
        spriteWorker: workerFactory('sprite-worker.js'),
    };
})();
