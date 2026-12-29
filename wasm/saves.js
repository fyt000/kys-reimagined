// IDBFS reconciles the entire mount. Never flush a failed initial read back
// over the user's database, and never run two reconciliations concurrently.
function createSaveStorage(FS, report) {
    let available = false;
    let payload = '';
    let pending;
    let dirty = false;
    let saveQueued = false;
    let warning = '';
    let failures = 0;

    function warn(message) {
        ++failures;
        warning = message;
        report();
    }

    function sync(populate) {
        return new Promise((resolve, reject) => {
            FS.syncfs(populate, error => error ? reject(error) : resolve());
        });
    }

    async function restore() {
        try {
            await sync(true);
            available = true;
        } catch (error) {
            console.error('[kys] IDBFS sync error', error);
            warn('無法讀取瀏覽器存檔。本次進度請匯出保存。');
        }
    }

    function remember(path) {
        // Keep a detached copy. A terminal WASM abort can make the virtual FS
        // unusable, but the export dialog only needs the serialized JSON.
        payload = FS.readFile(path, {encoding: 'utf8'});
    }

    function writeFailed(json) {
        if (json) payload = json;
        warn('存檔寫入失敗，請在離開前匯出存檔。');
    }

    async function drain() {
        while (dirty) {
            const saving = saveQueued;
            const previous = failures;
            dirty = false;
            saveQueued = false;
            try {
                await sync(false);
                // A settings write cannot confirm a failed save file write.
                if (saving && warning && previous === failures) {
                    warning = '';
                    report();
                }
            } catch (error) {
                console.error('[kys] IDBFS flush error', error);
                if (saving || !warning) warn(saving
                    ? '瀏覽器未能保存進度，請在離開前匯出存檔。'
                    : '瀏覽器未能保存設定。');
            }
        }
        pending = null;
    }

    function flush(path) {
        if (path) remember(path);
        if (!available) {
            if (path) report();
            return;
        }
        dirty = true;
        if (path) saveQueued = true;
        pending ??= drain();
    }

    // A hung storage operation must not prevent export or trap the player.
    async function beforeReload(timeout = 2500) {
        if (!pending) return true;
        const previous = failures;
        let timer;
        const completed = await Promise.race([
            pending.then(() => true),
            new Promise(resolve => { timer = setTimeout(() => resolve(false), timeout); }),
        ]);
        clearTimeout(timer);
        if (!completed) {
            warn('尚未確認存檔完成，請先匯出存檔。');
        }
        return completed && failures === previous;
    }

    return {
        restore, remember, flush, writeFailed, beforeReload,
        forget() {
            payload = '';
            if (warning) report();
        },
        get payload() { return payload; },
        get warning() { return warning; },
    };
}

function bindRecovery(module) {
    const panel = document.getElementById('recovery');
    const title = document.getElementById('recovery-title');
    const detail = document.getElementById('recovery-detail');
    const status = document.getElementById('recovery-status');
    const save = document.getElementById('export-recovery');
    const action = document.getElementById('recovery-action');
    let terminal = false;
    let forceReload = false;

    function update() {
        const storage = module.kysSaves;
        save.hidden = !storage?.payload;
        status.textContent = storage?.warning || (storage?.payload
            ? '可先匯出最近的存檔。重新載入後將失去尚未儲存的變更。' : '');
        if (!action.disabled) {
            action.textContent = terminal ? (forceReload || storage?.warning ? '仍要重新載入' : '重新載入遊戲') : '繼續遊玩';
        }
        panel.hidden = false;
    }

    function storageChanged() {
        if (!terminal) {
            if (!module.kysSaves.warning) {
                panel.hidden = true;
                return;
            }
            title.textContent = '瀏覽器儲存失敗';
            detail.textContent = '';
        }
        update();
    }

    function failedLoad(message, asset) {
        terminal = true;
        document.getElementById('wrap').inert = true;
        document.getElementById('overlay').style.display = 'none';
        panel.classList.add('terminal');
        title.textContent = message;
        detail.textContent = asset;
        update();
        (save.hidden ? action : save).focus();
    }

    save.onclick = () => {
        module.kysOpenExternalSaveDialog('匯出最近存檔', module.kysSaves.payload, false, 'kys-recovery.json');
    };
    action.onclick = async () => {
        if (!terminal) {
            panel.hidden = true;
            module.canvas.focus();
            return;
        }
        action.disabled = true;
        action.textContent = '正在確認存檔…';
        if (forceReload || !module.kysSaves || await module.kysSaves.beforeReload()) {
            if (globalThis.kysLauncher && !module.kysLocal) globalThis.kysLauncher.refresh();
            else location.reload();
            return;
        }
        forceReload = true;
        action.disabled = false;
        update();
    };
    return {storageChanged, failedLoad};
}
