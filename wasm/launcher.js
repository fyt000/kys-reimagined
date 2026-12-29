// Inlined before the first external script in the hosted release only.
function createLauncher(version, files) {
    const page = new URL(location.href);
    const retry = page.searchParams.get('kys-refresh');
    let refreshing = false;
    let scriptFailed = false;
    const repairs = [];

    function refresh(reason = 'engine') {
        refreshing = true;
        page.searchParams.set('kys-refresh', reason + '-' + Date.now());
        location.replace(page.href);
    }

    // A stale-page redirect still leaves the new build one recovery attempt.
    function canRetry() {
        return (retry === null || retry.startsWith('update-')) && navigator.onLine;
    }

    function retryStartup() {
        if (refreshing) return true;
        if (!canRetry()) return false;
        refresh();
        return true;
    }

    // A failed integrity check can prevent even the recovery UI from loading.
    function scriptError(event) {
        const script = event.target;
        if (!(script instanceof HTMLScriptElement) || !script.integrity || refreshing) return;
        scriptFailed = true;
        if (!canRetry()) {
            const name = new URL(script.src).pathname.split('/').pop();
            document.getElementById('status').textContent =
                '啟動程式載入失敗，請檢查網路連線後重新載入。' + name + ' · ' + version.slice(0, 8);
            return;
        }
        // Refresh every failed HTTP cache entry before a single navigation.
        // The async Emscripten script can fail after the parser has finished.
        if (!repairs.length) {
            const finish = () => { if (!refreshing) refresh('script'); };
            const deadline = setTimeout(finish, 5000);
            window.addEventListener('load', async () => {
                await Promise.all(repairs);
                clearTimeout(deadline);
                finish();
            }, {once: true});
        }
        repairs.push(fetch(script.src, {cache: 'reload', integrity: script.integrity}).catch(() => {}));
    }
    window.addEventListener('error', scriptError, true);

    async function checkVersion() {
        const controller = new AbortController();
        const timer = setTimeout(() => controller.abort(), 3000);
        try {
            const response = await fetch('kys-version.json', {
                cache: 'no-store', signal: controller.signal,
            });
            if (response.ok) {
                const current = await response.json();
                if (retry === null && /^[a-f0-9]{24}$/.test(current) && current !== version && navigator.onLine) {
                    refresh('update');
                }
            }
        } catch {
            // Offline play and transient network failures can use the cached launcher.
        } finally {
            clearTimeout(timer);
        }
    }

    const check = checkVersion();
    const url = name => files[name];
    const hash = name => new URL(url(name), page).searchParams.get('v');
    return {
        version, refresh, retryStartup, url,
        async ready() {
            window.removeEventListener('error', scriptError, true);
            await check;
            return !refreshing && !scriptFailed;
        },
        fetchWasm: name => fetch(url(name), {
            cache: retry?.startsWith('engine-') ? 'reload' : 'force-cache',
            // Fetch integrity buffers the entire download. Prefer streaming
            // compilation and a parallel check where Web Crypto is available.
            integrity: globalThis.crypto?.subtle ? '' : 'sha256-' + hash(name),
        }),
        verifyWasm: globalThis.crypto?.subtle && (async (name, response) => {
            if (await packDigest(await response.arrayBuffer()) !== hash(name)) {
                const error = new Error('WASM does not match the launcher');
                error.name = 'IntegrityError';
                throw error;
            }
        }),
        started() {
            if (retry !== null) {
                page.searchParams.delete('kys-refresh');
                history.replaceState(history.state, '', page.href);
            }
        },
    };
}
