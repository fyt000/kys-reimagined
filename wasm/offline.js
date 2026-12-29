// Only read indexed game data, even when the ZIP also contains a Windows
// release. Never run its programs or trust it to specify paths or sizes.
async function packDigest(bytes) {
    const digest = await crypto.subtle.digest('SHA-256', bytes);
    return btoa(String.fromCharCode(...new Uint8Array(digest)));
}

async function readPackIndex(file) {
    // ZIP comment ends with a base64 SHA-256, index length and format tag.
    const trailer = await file.slice(-56).text();
    const length = Number(trailer.slice(44, 52));
    if (!trailer.endsWith('KYS1') || !Number.isInteger(length) || length < 2 ||
        length + 56 > Math.min(65535, file.size)) {
        throw new Error('請選擇支援離線遊玩的金群自走棋 ZIP。舊版 Windows 壓縮檔無法使用。');
    }
    const end = file.size - 56 - length;
    const index = await file.slice(end, end + length).text();
    if (!/^\[\d+(,\d+)*\]$/.test(index)) throw new Error('資源包索引已損壞。');
    return {offsets: JSON.parse(index), hash: trailer.slice(0, 44), end};
}

async function openGamePack(file, manifest, storedIndex) {
    if (!globalThis.crypto?.subtle) throw new Error('請透過 HTTPS 開啟遊戲以驗證資源包。');
    const {offsets, hash, end = file.size} = storedIndex ?? await readPackIndex(file);
    if (hash !== await packDigest(new TextEncoder().encode(manifest.hashes.join('')))) {
        throw new Error('資源包版本不符，請選擇與遊戲版本相符的 ZIP。');
    }
    const entries = new Map();
    let previousEnd = 0;
    if (offsets.length === manifest.files.length) {
        for (const [i, start] of offsets.entries()) {
            const stop = start + manifest.sizes[i];
            if (!Number.isSafeInteger(start) || start < previousEnd || stop > end) break;
            entries.set('kys' + manifest.files[i], {start, stop, hash: manifest.hashes[i]});
            previousEnd = stop;
        }
    }
    if (!entries.size || entries.size !== manifest.files.length) throw new Error('資源包索引已損壞。');

    async function readAsset(url) {
        const entry = entries.get(url);
        if (!entry) throw new Error('資源包缺少檔案 ' + url);
        try {
            const bytes = await file.slice(entry.start, entry.stop).arrayBuffer();
            if (await packDigest(bytes) !== entry.hash) throw new Error('資源檔案已損壞');
            return new Response(bytes, {headers: {'Content-Length': String(bytes.byteLength)}});
        } catch (cause) {
            // Local I/O errors must never enter the HTTP transport retry path.
            throw new Error('無法讀取資源包 ' + url, {cause});
        }
    }
    // Store one contiguous slice and a separate index. WebKit can return
    // bytes from the wrong range when re-slicing a persisted composite Blob.
    return {
        fetch: readAsset,
        copy: () => ({copy: file.slice(0, previousEnd), index: {offsets, hash}}),
    };
}

async function prepareOfflineLauncher() {
    if (!navigator.serviceWorker) throw new Error('此瀏覽器無法保存啟動程式。');
    const script = new URL('./kys-sw.js', location.href);
    const scope = new URL(location.pathname, location.href).href;
    // The controller can serve a newer page while its successor is still
    // installing. addAll publishes the verified shell in one cache operation.
    async function saved() {
        return !globalThis.kysLauncher || await caches.match(scope, {
            cacheName: 'kys-shell:' + scope + ':' + globalThis.kysLauncher.version,
        });
    }
    let registration;
    if (navigator.serviceWorker.controller?.scriptURL === script.href) {
        if (await saved()) return;
        registration = await navigator.serviceWorker.getRegistration(scope);
        if (!registration.installing) await registration.update();
    } else {
        registration = await navigator.serviceWorker.register(script, {scope});
    }
    const worker = registration.installing || registration.waiting || registration.active;
    await new Promise((resolve, reject) => {
        function check() {
            // An update waits for open tabs to close before activation.
            if (worker.state === 'activated' || (worker.state === 'installed' && registration.active)) resolve();
            else if (worker.state === 'redundant') reject(new Error('無法保存啟動程式。'));
            else return;
            worker.removeEventListener('statechange', check);
        }
        worker.addEventListener('statechange', check);
        check();
    });
    if (!await saved()) throw new Error('尚未保存本版本的啟動程式。');
}

// Direct Worker requests can fall outside the game page's service worker
// scope. Fetch through the controlled page, never from the selected archive.
async function launcherWorker(path) {
    const response = await fetch(globalThis.kysLauncher?.url(path) ?? path);
    if (!response.ok) throw new Error('無法讀取啟動程式 ' + path);
    const url = URL.createObjectURL(await response.blob());
    return () => new Worker(url);
}

// Keep large optional copies completely separate from IDBFS save syncs.
// Both forms of the hosted URL share a single most recently remembered pack.
function gamePackRecord(operation, record) {
    const key = location.pathname.replace(/\.html$/, '');
    return new Promise((resolve, reject) => {
        const open = indexedDB.open('kys-offline', 1);
        open.onupgradeneeded = () => open.result.createObjectStore('packs');
        open.onerror = () => reject(open.error);
        open.onsuccess = () => {
            const db = open.result;
            try {
                const tx = db.transaction('packs', operation === 'get' ? 'readonly' : 'readwrite');
                const packs = tx.objectStore('packs');
                const request = operation === 'put' ? packs.put(record, key) : packs[operation](key);
                tx.oncomplete = () => resolve(request.result);
                tx.onabort = () => reject(tx.error);
            } catch (error) {
                reject(error);
            } finally {
                db.close();
            }
        };
    });
}

// Call from the player's click, so a browser can prompt for renewed access.
async function reopenGamePack(record) {
    if (record.copy) return record.copy;
    const permission = {mode: 'read'};
    if (await record.handle.queryPermission(permission) !== 'granted' &&
        await record.handle.requestPermission(permission) !== 'granted') {
        throw new Error('未取得讀取權限，請重新選擇資源包。');
    }
    return record.handle.getFile();
}

// Standalone HTML and test fixtures already supply their own game source.
function chooseGameSource(manifest) {
    const params = new URLSearchParams(location.search);
    if (!manifest || globalThis.kysStandalone || !/\/kyschess(?:\.html)?$/.test(location.pathname) ||
        params.has('online')) return Promise.resolve();
    const chooser = document.getElementById('game-source');
    const message = document.getElementById('source-note');
    const input = document.getElementById('game-pack');
    const online = document.getElementById('play-online');
    const local = document.getElementById('play-local');
    const lastPack = document.getElementById('last-pack');
    const recent = document.getElementById('play-recent');
    const forget = document.getElementById('forget-pack');
    const option = document.getElementById('remember-option');
    const remember = document.getElementById('remember-pack');
    const apple = document.getElementById('apple-help');
    const ios = /iPhone|iPad|iPod/.test(navigator.userAgent) ||
        (navigator.userAgent.includes('Macintosh') && navigator.maxTouchPoints > 1);
    apple.hidden = !ios || navigator.standalone === true;
    apple.open = !apple.hidden && innerHeight >= 620;
    let useHandles = typeof globalThis.showOpenFilePicker === 'function';
    let saved;

    function configurePicker() {
        // Never make an extra copy of a large ZIP without explicit consent.
        remember.checked = useHandles;
        const size = Math.ceil(manifest.sizes.reduce((a, b) => a + b, 0) / 1e6);
        document.getElementById('remember-label').textContent = useHandles
            ? '記住選取的檔案位置（僅讀取）'
            : '在瀏覽器保留資源副本（另佔約 ' + size + ' MB）';
    }

    function showRecord(record) {
        saved = record;
        lastPack.hidden = !saved;
        if (saved) apple.open = false;
        document.getElementById('recent-name').textContent = saved?.name || '';
        forget.textContent = saved?.copy ? '刪除副本' : '忘記';
        local.textContent = saved ? '選擇其他資源包' : '選擇離線資源包';
    }

    function busy(value) {
        online.disabled = local.disabled = recent.disabled = forget.disabled = remember.disabled = value;
    }

    document.getElementById('overlay').classList.add('choosing');
    chooser.hidden = false;
    configurePicker();
    gamePackRecord('get').then(record => {
        if (chooser.hidden) return;
        showRecord(record);
        option.hidden = false;
    }).catch(error => console.warn('[kys] pack history unavailable', error));

    return new Promise(resolve => {
        function start(source) {
            chooser.hidden = true;
            saved = undefined;
            document.getElementById('overlay').classList.remove('choosing');
            resolve(source);
        }
        online.onclick = () => start();
        forget.onclick = async () => {
            busy(true);
            try {
                await gamePackRecord('delete');
                showRecord(null);
                remember.checked = false;
                message.textContent = '已移除記錄，原始 ZIP 和遊戲存檔皆保留。';
            } catch (error) {
                message.textContent = '無法移除記錄，請檢查瀏覽器儲存設定。';
            } finally {
                busy(false);
            }
        };

        function failed(error) {
            busy(false);
            if (error.name === 'AbortError') return;
            message.textContent = error.name === 'Error' ? error.message : '無法讀取檔案，請重新選擇資源包。';
        }

        recent.onclick = () => {
            busy(true);
            return reopenGamePack(saved).then(file => play(file, {record: saved})).catch(failed);
        };
        local.onclick = async () => {
            if (!useHandles) return input.click();
            busy(true);
            let handle;
            try {
                [handle] = await showOpenFilePicker({
                    id: 'kys-assets',
                    types: [{description: '離線資源包', accept: {'application/zip': ['.zip']}}],
                });
            } catch (error) {
                busy(false);
                if (error.name === 'AbortError') return;
                // Embedded pages can expose the API but disallow the picker.
                useHandles = false;
                configurePicker();
                message.textContent = '請再按一次選擇資源包，改用一般檔案選擇器。';
                return;
            }
            return handle.getFile().then(file => play(file, {handle})).catch(failed);
        };
        input.onchange = () => {
            const file = input.files[0];
            if (!file) return;
            input.value = '';
            busy(true);
            return play(file).catch(failed);
        };

        async function play(file, {handle, record} = {}) {
            message.textContent = '正在檢查資源包…';
            const pack = await openGamePack(file, manifest, record?.index);
            let warning = '';
            if (!record && !option.hidden && remember.checked) {
                message.textContent = handle ? '正在記住檔案位置…' : '正在儲存資源包副本…';
                try {
                    await gamePackRecord('put', handle
                        ? {name: file.name, handle}
                        : {name: file.name, ...pack.copy()});
                } catch (error) {
                    console.warn('[kys] could not remember pack', error);
                    warning = '無法記住此資源包，下次請重新選取。';
                }
            }
            message.textContent = '正在保存啟動程式，完成後即可離線遊玩…';
            const source = {fetch: pack.fetch};
            let timer;
            try {
                await Promise.race([
                    prepareOfflineLauncher(),
                    new Promise((_, reject) => { timer = setTimeout(() => reject(new Error('逾時')), 30000); }),
                ]);
                const [music, sprites] = await Promise.allSettled([
                    launcherWorker('music-worker.js'), launcherWorker('sprite-worker.js'),
                ]);
                source.musicWorker = music.value;
                source.spriteWorker = sprites.value;
            } catch (error) {
                console.warn('[kys] offline launcher unavailable', error);
                warning += '無法保存啟動程式，下次開啟仍需連線。';
            } finally {
                clearTimeout(timer);
            }
            if (warning) {
                message.textContent = warning;
                lastPack.hidden = option.hidden = true;
                local.textContent = '繼續使用本機資源包';
                online.disabled = local.disabled = false;
                local.onclick = () => start(source);
                return;
            }
            start(source);
        }
    });
}
