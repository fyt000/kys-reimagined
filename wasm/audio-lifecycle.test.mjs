import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const shell = fs.readFileSync(new URL('./shell.html', import.meta.url), 'utf8');
const source = shell.match(/<script id="audio-lifecycle">([\s\S]*?)<\/script>/)[1];

function page(context) {
    const window = new EventTarget();
    const document = new EventTarget();
    const warnings = [];
    vm.runInNewContext(source, {
        window, document, Module: {SDL3: {audioContext: context}},
        console: {warn: (...args) => warnings.push(args)},
    });
    return {
        warnings,
        input: type => window.dispatchEvent(new Event(type)),
        hide(hidden) {
            document.hidden = hidden;
            document.dispatchEvent(new Event('visibilitychange'));
        },
    };
}

test('a tap retries rejected foreground audio without resuming in the background', async () => {
    let attempts = 0;
    const context = {
        state: 'running',
        async suspend() { this.state = 'suspended'; },
        async resume() {
            if (++attempts === 1) throw new Error('User activation required');
            this.state = 'running';
        },
    };
    const game = page(context);
    game.hide(true);
    await Promise.resolve();
    game.input('focus');
    assert.equal(attempts, 0);
    game.hide(false);
    await Promise.resolve();
    assert.equal(game.warnings.length, 1);
    game.input('touchend');
    game.input('pointerup');
    assert.equal(context.state, 'running');
    assert.equal(attempts, 2);
});

test('a late suspension after a quick app switch is reversed', async () => {
    const context = {
        state: 'running',
        async suspend() { await Promise.resolve(); this.state = 'suspended'; },
        async resume() { this.state = 'running'; },
    };
    const game = page(context);
    game.hide(true);
    game.hide(false);
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(context.state, 'running');
});

test('focus, page restoration and input recover interrupted audio independently', () => {
    for (const type of ['focus', 'pageshow', 'pointerup', 'keydown']) {
        const context = {state: 'interrupted', async resume() { this.state = 'running'; }};
        const game = page(context);
        game.input(type);
        assert.equal(context.state, 'running');
        context.state = 'closed';
        game.input(type);
        assert.equal(context.state, 'closed');
    }
});
