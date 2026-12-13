// The network never calls back into an unwound Asyncify stack. The game polls
// take() once per frame and opens only fully populated local files.
function createMusicLoader(assets, fetchAsset = fetch, budget = 12 * 1024 * 1024) {
    const cache = new Map();
    const pending = new Map();
    const queue = [];
    let bytes = 0;
    let running = 0;
    let current, speculative;

    function pump() {
        while (running < 4 && queue.length) {
            const job = queue.shift();
            if (!job.wanted()) {
                job.resolve(null);
                continue;
            }
            ++running;
            job.run().then(job.resolve, job.reject).finally(() => {
                --running;
                pump();
            });
        }
    }

    function schedule(run, wanted) {
        return new Promise((resolve, reject) => {
            queue.push({run, wanted, resolve, reject});
            pump();
        });
    }

    async function unpack(name, immutable) {
        const response = await fetchAsset('kys/game/music/banks/' + name + '.bin', {
            cache: immutable ? 'force-cache' : 'no-cache',
            signal: AbortSignal.timeout?.(30000)
        });
        if (!response.ok) throw new Error('Music HTTP ' + response.status);
        const stream = response.body.pipeThrough(new DecompressionStream('gzip'));
        return new Uint8Array(await new Response(stream).arrayBuffer());
    }

    function evict(name) {
        const data = cache.get(name);
        if (data) bytes -= data.length;
        cache.delete(name);
    }

    function cached(name, wanted, immutable) {
        const hit = cache.get(name);
        if (hit) {
            cache.delete(name);
            cache.set(name, hit);
            return Promise.resolve(hit);
        }
        const existing = pending.get(name);
        if (existing) {
            existing.users.add(wanted);
            return existing.promise;
        }
        const users = new Set([wanted]);
        const promise = schedule(() => unpack(name, immutable), () => [...users].some(f => f()))
            .then(data => {
                if (!data) return null;
                cache.set(name, data);
                bytes += data.length;
                while (bytes > budget) {
                    evict(cache.keys().next().value);
                }
                return data;
            }).finally(() => pending.delete(name));
        pending.set(name, {users, promise});
        return promise;
    }

    async function assemble(id, wanted) {
        const template = await cached(id, wanted, false);
        if (!wanted()) return;
        const split = template.indexOf(10);
        const header = JSON.parse(new TextDecoder().decode(template.subarray(0, split)));
        if (!header.chunks.every(hash => /^[a-f0-9]{64}$/.test(hash)) ||
            !Number.isSafeInteger(header.length) || header.length <= 0 || header.length > 16 * 1024 * 1024)
            throw new Error('Invalid music template');
        // Promise results retain their byte arrays even if the cache evicts them.
        const chunks = await Promise.all(header.chunks.map(hash => cached(hash, wanted, true)));
        if (!wanted()) return;
        const bank = new Uint8Array(header.length);
        const metadata = template.subarray(split + 1);
        bank.set(metadata.subarray(0, header.prefix));
        let offset = header.prefix;
        for (const [index, start, count] of header.copies) {
            const sample = chunks[index].subarray(start, start + count);
            if (sample.length !== count) throw new Error('Truncated music chunk');
            bank.set(sample, offset);
            offset += count;
        }
        if (offset + metadata.length - header.prefix !== bank.length) throw new Error('Invalid SF3 length');
        bank.set(metadata.subarray(header.prefix), offset);
        if (globalThis.crypto?.subtle) {
            const hash = new Uint8Array(await crypto.subtle.digest('SHA-256', bank));
            if (Array.from(hash, b => b.toString(16).padStart(2, '0')).join('') !== header.sha256) {
                header.chunks.forEach(evict);
                throw new Error('Invalid SF3 checksum');
            }
        }
        return bank;
    }

    function request(id, prefetch = false) {
        if (id < 0) {
            current = speculative = undefined;
            return;
        }
        if (current?.id === id) return;
        if (speculative?.id === id) {
            if (!prefetch) {
                current = speculative;
                speculative = undefined;
            }
            return;
        }
        const job = {id};
        if (prefetch) speculative = job;
        else {
            current = job;
            speculative = undefined;
        }
        const wanted = () => current === job || speculative === job;
        const midi = assets.find('/game/music/' + id + '.mid');
        if (midi?._loadError) assets.invalidateFile('/game/music/' + id + '.mid');
        Promise.all([midi ? assets.load(midi) : Promise.reject(new Error('Missing MIDI')), assemble(id, wanted)])
            .then(([, bank]) => {
                if (wanted()) job.bank = bank;
            }).catch(error => {
                if (!wanted()) return;
                if (current === job) current = undefined;
                if (speculative === job) speculative = undefined;
                evict(id);
                console.warn('Music ' + id + ' unavailable', error);
            });
    }

    function take() {
        if (!current?.bank) return null;
        const bank = current.bank;
        current = undefined;
        return bank;
    }

    // Start the grace period only when other battle assets have finished.
    // Abandon this speculative request on timeout, without touching current music.
    function waitingForPrefetch(id, now) {
        if (speculative?.id !== id || speculative.bank) return false;
        speculative.deadline ??= now + 5000;
        if (now < speculative.deadline) return true;
        speculative = undefined;
        console.warn('Music ' + id + ' timed out during battle preparation');
        return false;
    }

    function takePrefetched(id) {
        if (speculative?.id !== id || !speculative.bank) return null;
        const bank = speculative.bank;
        speculative = undefined;
        return bank;
    }

    return {request, take, waitingForPrefetch, takePrefetched};
}