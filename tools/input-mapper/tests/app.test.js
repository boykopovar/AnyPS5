import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {setImmediate} from 'node:timers/promises';
import {translate} from '../i18n.js';
import {settings as settingDefinitions} from '../validation.js';

class MockElement extends EventTarget {
    children = [];
    dataset = {};
    attributes = new Map();
    style = {setProperty() {}, removeProperty() {}};
    className = '';
    value = '';
    textContent = '';
    disabled = false;
    hidden = false;
    focused = false;
    classList = {toggle() {}};

    constructor(tag = 'div', hidden = false) {
        super();
        this.tagName = tag.toUpperCase();
        this.hidden = hidden;
    }

    setAttribute(name, value) { this.attributes.set(name, String(value)); }
    getAttribute(name) { return this.attributes.get(name); }
    removeAttribute(name) { this.attributes.delete(name); }
    append(...nodes) {
        for (const node of nodes) {
            if (typeof node === 'object' && node) {
                node.parentElement = this;
                this.children.push(node);
            }
        }
    }
    replaceChildren(...nodes) {
        this.children = [];
        this.append(...nodes);
    }
    replaceWith(next) {
        const parent = this.parentElement;
        parent.children[parent.children.indexOf(this)] = next;
        next.parentElement = parent;
        this.parentElement = null;
    }
    focus() {
        this.focused = true;
        document.activeElement = this;
    }
    scrollIntoView() {}
    click() { this.dispatchEvent(new Event('click')); }
    remove() {
        if (this.parentElement) this.parentElement.children = this.parentElement.children.filter(child => child !== this);
        this.parentElement = undefined;
    }
    closest(selector) {
        for (let node = this; node; node = node.parentElement) {
            if (matches(node, selector)) return node;
        }
        return null;
    }
    querySelectorAll(selector) {
        const parts = selector.trim().split(/\s+/u);
        let nodes = [this];
        for (const part of parts) {
            const next = [];
            const walk = node => {
                for (const child of node.children) {
                    if (matches(child, part)) next.push(child);
                    walk(child);
                }
            };
            for (const node of nodes) walk(node);
            nodes = next;
        }
        return nodes;
    }
    querySelector(selector) { return this.querySelectorAll(selector)[0] ?? null; }
}

function matches(node, selector) {
    if (selector === '[hidden]') return node.hidden;
    if (selector.startsWith('.')) return node.className.split(/\s+/u).includes(selector.slice(1));
    if (selector === '[aria-invalid="true"]') return node.getAttribute('aria-invalid') === 'true';
    if (selector === '[aria-expanded="true"]') return node.getAttribute('aria-expanded') === 'true';
    if (selector === '[data-view]') return Object.hasOwn(node.dataset, 'view');
    const attr = /^\[data-action="([^"]+)"\]$/u.exec(selector);
    if (attr) return node.dataset.action === attr[1];
    return node.tagName === selector.toUpperCase();
}

async function setup(t, name, storage) {
    const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
    const elements = new Map([...html.matchAll(/<(\w+)[^>]+\bid="([^"]+)"[^>]*>/gu)].map(match => [
        match[2], new MockElement(match[1], /\shidden(?:\s|>)/u.test(match[0]))
    ]));
    const get = id => {
        if (!elements.has(id)) elements.set(id, new MockElement('div'));
        return elements.get(id);
    };
    const root = new MockElement('body');
    for (const node of elements.values()) root.append(node);
    for (const [, view] of html.matchAll(/<a\b[^>]*\bdata-view="([^"]+)"[^>]*>/gu)) {
        const link = new MockElement('a');
        link.dataset.view = view;
        root.append(link);
    }
    let dialogDecision = 'cancel';
    let dialogOpens = 0;
    const replaceDialog = get('replace-dialog');
    replaceDialog.showModal = () => {
        dialogOpens++;
        replaceDialog.returnValue = dialogDecision;
        queueMicrotask(() => replaceDialog.dispatchEvent(new Event('close')));
    };
    const captureDialog = get('capture-dialog');
    captureDialog.showModal = () => { captureDialog.open = true; };
    captureDialog.close = () => { captureDialog.open = false; };
    get('picker-dialog').close = () => {};
    const draftDialog = get('draft-dialog');
    draftDialog.showModal = () => { draftDialog.open = true; };
    draftDialog.close = () => { draftDialog.open = false; };
    const globals = {
        document: {
            body: root,
            documentElement: {lang: '', dir: 'ltr'},
            activeElement: null,
            getElementById: get,
            createElement: tag => new MockElement(tag),
            querySelector: selector => root.querySelector(selector),
            querySelectorAll: selector => selector.startsWith('[data-i18n') ? [] : root.querySelectorAll(selector)
        },
        window: Object.assign(new EventTarget(), {scrollTo() {}, requestAnimationFrame: queueMicrotask}),
        navigator: {clipboard: {}},
        location: {hash: ''},
        history: {pushState() {}},
        localStorage: {getItem() { return null; }, setItem() {}},
        sessionStorage: storage ?? {getItem() { return null; }, setItem() {}, removeItem() {}},
        setInterval: () => 0
    };
    for (const [key, value] of Object.entries(globals)) {
        const original = Object.getOwnPropertyDescriptor(globalThis, key);
        Object.defineProperty(globalThis, key, {value, configurable: true, writable: true});
        t.after(() => {
            if (original) Object.defineProperty(globalThis, key, original);
            else delete globalThis[key];
        });
    }
    await import(new URL(`../app.js?${name}`, import.meta.url));
    return {
        get,
        setDialogDecision(value) { dialogDecision = value; },
        dialogOpens: () => dialogOpens,
        async importFile(filename, text, pendingRead) {
            const bytes = new TextEncoder().encode(text);
            const file = {
                name: filename,
                size: bytes.byteLength,
                async arrayBuffer() {
                    await pendingRead;
                    return bytes.buffer;
                }
            };
            const input = get('file');
            input.files = [file];
            input.dispatchEvent(new Event('change'));
            await setImmediate();
        }
    };
}

function viewLink(view) {
    return document.querySelectorAll('[data-view]').find(link => link.dataset.view === view);
}

function viewClick(properties = {}) {
    return Object.assign(new Event('click', {cancelable: true}), {button: 0}, properties);
}

for (const direction of ['ltr', 'rtl']) {
    test('category buttons leave browser shortcuts alone in ' + direction, async t => {
        const app = await setup(t, 'category-shortcuts-' + direction);
        document.documentElement.dir = direction;
        const categories = app.get('categories').children;
        const search = app.get('search');
        search.value = 'Cross';
        search.dispatchEvent(new Event('input'));
        categories[1].focus();
        const press = (key, modifiers) => {
            const event = Object.assign(new Event('keydown', {cancelable: true}), {key}, modifiers);
            document.activeElement.dispatchEvent(event);
            return event.defaultPrevented;
        };

        assert.equal(press('ArrowLeft', {altKey: true}), false);
        assert.equal(press('ArrowRight', {altKey: true}), false);
        assert.equal(press('ArrowLeft', {metaKey: true}), false);
        assert.equal(press('End', {ctrlKey: true}), false);
        assert.equal(search.value, 'Cross');
        assert.ok(document.activeElement === categories[1]);

        assert.equal(press('ArrowRight'), true);
        assert.equal(search.value, '');
        assert.ok(document.activeElement === categories[direction === 'rtl' ? 0 : 2]);
    });
}

test('view links handle an ordinary primary click in the current tab', async t => {
    const app = await setup(t, 'view-link-primary');
    const link = viewLink('configuration');
    const click = viewClick();

    assert.equal(app.get('configuration').hidden, true);
    link.dispatchEvent(click);

    assert.equal(click.defaultPrevented, true);
    assert.equal(app.get('configuration').hidden, false);
    assert.equal(app.get('mappings').hidden, true);
    assert.equal(link.getAttribute('aria-current'), 'page');
});

for (const [name, properties] of [
    ['Alt-click', {altKey: true}],
    ['Ctrl-click', {ctrlKey: true}],
    ['Command-click', {metaKey: true}],
    ['Shift-click', {shiftKey: true}],
    ['middle click', {button: 1}],
    ['secondary click', {button: 2}]
]) {
    test('view links leave ' + name + ' to the browser', async t => {
        const app = await setup(t, 'view-link-' + name);
        const click = viewClick(properties);

        viewLink('help').dispatchEvent(click);

        assert.equal(click.defaultPrevented, false);
        assert.equal(app.get('help').hidden, true);
        assert.equal(app.get('mappings').hidden, false);
    });
}

test('view links leave an already cancelled click alone', async t => {
    const app = await setup(t, 'view-link-cancelled');
    const click = viewClick();
    click.preventDefault();
    const preventDefault = t.mock.method(click, 'preventDefault');

    viewLink('help').dispatchEvent(click);

    assert.equal(preventDefault.mock.callCount(), 0);
    assert.equal(app.get('help').hidden, true);
    assert.equal(app.get('mappings').hidden, false);
});

for (const outcome of ['valid', 'invalid', 'failed']) {
    test(`a late ${outcome} read cannot affect a newer import`, async t => {
        const app = await setup(t, `stale-import-${outcome}`);
        const read = Promise.withResolvers();
        const first = outcome === 'invalid' ? 'NotAnAction = KEY:F\n' : 'Cross = KEY:F\n';
        await app.importFile('first.ini', first, read.promise);
        await app.importFile('second.ini', 'Cross = KEY:J\n');
        assert.equal(app.get('preview').value, 'Cross = KEY:J\n');
        const status = app.get('status').textContent;

        if (outcome === 'failed') read.reject(new Error('File is unavailable'));
        else read.resolve();
        await setImmediate();

        assert.equal(app.get('preview').value, 'Cross = KEY:J\n');
        assert.equal(app.get('status').textContent, status);
        assert.equal(app.get('import-report').children[0].textContent, 'Import read successfully');
        assert.equal(app.dialogOpens(), 0);
    });
}

test('repeated activation keys cannot reopen capture after a binding', async t => {
    const app = await setup(t, 'capture-repeat', draftStorage());
    await app.importFile('first.ini', 'Screenshot = KEY:Q\n');
    const search = app.get('search');
    search.value = 'Screenshot';
    search.dispatchEvent(new Event('input'));
    const action = app.get('mappings').querySelector('[data-action="Screenshot"]');
    const capture = action.querySelectorAll('button').find(button => button.textContent === 'Capture');
    for (const [code, key, value] of [['Enter', 'Enter', 'Return'], ['NumpadEnter', 'Enter', 'Keypad Enter'], ['Space', ' ', 'Space']]) {
        const press = repeat => Object.assign(new Event('keydown', {cancelable: true}), {code, key, repeat});
        capture.click();
        window.dispatchEvent(press(false));
        assert.equal(app.get('capture-dialog').open, false);
        assert.equal(app.get('preview').value, `Screenshot = KEY:${value}\n`);
        assert.ok(document.activeElement === capture);
        assert.equal(capture.dispatchEvent(press(true)), false, code);
        assert.equal(capture.dispatchEvent(press(false)), true, code);
    }
});

for (const [code, key, value] of [['KeyA', 'a', 'A'], ['Backspace', 'Backspace', 'Backspace']]) {
    test(`a captured key cannot repeat into search after filtering out its row (${code})`, async t => {
        const app = await setup(t, 'capture-search-' + code, draftStorage());
        await app.importFile('first.ini', 'Screenshot = KEY:V\n');
        const search = app.get('search');
        changeValue(search, 'KEY:V', 'input');
        const action = app.get('mappings').querySelector('[data-action="Screenshot"]');
        const capture = action.querySelectorAll('button').find(button => button.textContent === 'Capture');
        const press = repeat => Object.assign(new Event('keydown', {cancelable: true}), {code, key, repeat});
        capture.click();
        window.dispatchEvent(press(false));
        assert.equal(app.get('preview').value, `Screenshot = KEY:${value}\n`);
        assert.equal(action.hidden, true);
        assert.ok(document.activeElement === search);
        assert.equal(search.dispatchEvent(press(true)), false);
        assert.equal(search.dispatchEvent(Object.assign(press(true), {code: 'KeyZ', key: 'z'})), true);
        search.dispatchEvent(new Event('blur'));
        search.focus();
        assert.equal(search.dispatchEvent(press(true)), false);
        if (code === 'Backspace') window.dispatchEvent(Object.assign(new Event('keyup'), {code, key}));
        else assert.equal(window.dispatchEvent(press(false)), true);
        assert.equal(search.dispatchEvent(press(true)), true);
    });
}

for (const outcome of ['replace', 'cancel', 'discard', 'invalid']) {
    test('capture during a delayed import: ' + outcome, async t => {
        const storage = draftStorage();
        const app = await setup(t, 'capture-import-' + outcome, storage);
        await app.importFile('first.ini', 'Cross = KEY:J\n');
        const read = Promise.withResolvers();
        const replacement = outcome === 'invalid' ? 'Square = invalid\n' : 'Square = KEY:Z\n';
        await app.importFile('second.ini', replacement, read.promise);

        const cross = app.get('mappings').querySelector('[data-action="Cross"]');
        const confirmation = app.get('replace-dialog');
        const dirty = outcome === 'cancel' || outcome === 'discard';
        if (dirty) {
            changeValue(cross.querySelectorAll('select')[1], 'F');
            confirmation.showModal = () => { confirmation.open = true; };
        }
        const draft = storage.getItem(draftKey);
        const capture = cross.querySelectorAll('button').find(button => button.textContent === 'Capture');
        capture.click();
        assert.equal(app.get('capture-dialog').open, true);
        read.resolve();
        await setImmediate();

        const key = Object.assign(new Event('keydown', {cancelable: true}), {code: dirty ? 'Enter' : 'KeyV'});
        if (outcome === 'invalid') {
            assert.equal(app.get('preview').value, 'Cross = KEY:J\n');
            assert.equal(app.get('capture-dialog').open, true);
            assert.equal(window.dispatchEvent(key), false);
            assert.equal(app.get('preview').value, 'Cross = KEY:V\n');
            return;
        }

        assert.equal(app.get('capture-dialog').open, false);
        assert.equal(window.dispatchEvent(key), true);
        if (dirty) {
            assert.equal(confirmation.open, true);
            assert.ok(draft);
            assert.equal(storage.getItem(draftKey), draft);
            confirmation.open = false;
            confirmation.returnValue = outcome;
            if (outcome === 'discard') capture.click();
            confirmation.dispatchEvent(new Event('close'));
            await setImmediate();
        }
        if (outcome === 'cancel') {
            assert.equal(app.get('preview').value, 'Cross = KEY:F\n');
            assert.equal(storage.getItem(draftKey), draft);
        } else {
            assert.equal(app.get('capture-dialog').open, false);
            assert.equal(app.get('preview').value, replacement);
            assert.equal(app.get('status').textContent, 'Imported second.ini.');
            assert.equal(storage.getItem(draftKey), null);
        }
    });
}

for (const picker of ['binding', 'language']) {
    test(`a delayed import with the ${picker} picker open`, async t => {
        const app = await setup(t, 'import-picker-' + picker);
        await app.importFile('first.ini', 'Cross = KEY:J\n');
        const read = Promise.withResolvers();
        await app.importFile('next.ini', 'Square = KEY:Z\n', read.promise);

        const trigger = picker === 'binding' ? app.get('mappings').querySelectorAll('.dropdown-trigger')[1] : app.get('settings');
        const dialog = app.get('picker-dialog');
        trigger.setAttribute('aria-expanded', 'true');
        dialog.open = true;
        dialog.close = () => { dialog.open = false; };
        read.resolve();
        await setImmediate();

        assert.equal(app.get('preview').value, 'Square = KEY:Z\n');
        assert.equal(dialog.open, picker === 'language');
    });
}

test('an import that finishes in Help shows its report on return to Controls', async t => {
    const app = await setup(t, 'import-while-reading-help');
    const read = Promise.withResolvers();
    await app.importFile('input.ini', 'Cross = KEY:J\n', read.promise);
    viewLink('help').dispatchEvent(viewClick());
    read.resolve();
    await setImmediate();

    const report = app.get('import-report');
    assert.equal(app.get('preview').value, 'Cross = KEY:J\n');
    assert.equal(report.hidden, true);
    viewLink('controls').dispatchEvent(viewClick());
    assert.equal(report.hidden, false);
    assert.equal(report.children[0].textContent, 'Import read successfully');
});

test('a delayed close cannot answer the confirmation for a newer import', async t => {
    const app = await setup(t, 'stale-confirmation');
    app.get('mappings').querySelector('.add-binding').click();
    const confirmation = app.get('replace-dialog');
    confirmation.showModal = () => { confirmation.open = true; };

    await app.importFile('first.ini', 'Cross = KEY:F\n');
    assert.equal(confirmation.open, true);
    const laterRead = Promise.withResolvers();
    await app.importFile('second.ini', 'Square = KEY:J\n', laterRead.promise);
    confirmation.open = false;
    confirmation.returnValue = 'cancel';
    laterRead.resolve();
    await setImmediate();
    assert.equal(confirmation.open, true);
    confirmation.dispatchEvent(new Event('close'));
    await setImmediate();
    assert.equal(app.get('preview').value, '');

    confirmation.open = false;
    confirmation.returnValue = 'discard';
    confirmation.dispatchEvent(new Event('close'));
    await setImmediate();
    assert.equal(app.get('preview').value, 'Square = KEY:J\n');
});

test('a late import cannot restore a configuration after reset', async t => {
    const app = await setup(t, 'stale-import-after-reset');
    await app.importFile('first.ini', 'Cross = KEY:F\n');
    const read = Promise.withResolvers();
    await app.importFile('pending.ini', 'Cross = KEY:J\n', read.promise);
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.get('preview').value, '');

    read.resolve();
    await setImmediate();

    assert.equal(app.get('preview').value, '');
    assert.equal(app.get('import-report').hidden, true);
});

test('cancelling replacement keeps the previous import report hidden and preserves unsaved edits', async t => {
    const app = await setup(t, 'cancel-hidden');
    app.get('mappings').querySelector('.add-binding').click();
    assert.equal(app.get('import-report').hidden, true);
    app.setDialogDecision('cancel');
    await app.importFile('other.ini', 'Cross = KEY:Space\nCross = KEY:Space\n');
    assert.equal(app.dialogOpens(), 1);
    assert.equal(app.get('import-report').hidden, true);
    assert.equal(app.get('import-report').children.length, 0);
    assert.equal(app.get('status').textContent, '');
    assert.equal(app.get('preview').value, '');
});

test('a failed file read clears an earlier import report and preserves the mapping', async t => {
    const app = await setup(t, 'import-read-error-report');
    const original = 'Cross = KEY:F7\n';
    await app.importFile('original.ini', original.repeat(2));
    const report = app.get('import-report');
    assert.equal(report.hidden, false);
    assert.equal(report.children[0].textContent, 'Import read successfully');

    const file = app.get('file');
    file.files = [{name: 'utf16.ini', size: 2, async arrayBuffer() { return Uint8Array.of(0xff, 0xfe).buffer; }}];
    file.dispatchEvent(new Event('change'));
    await setImmediate();

    assert.equal(app.get('status').textContent, 'Import failed: The file must be valid UTF-8 text.');
    assert.equal(app.get('preview').value, original);
    assert.equal(report.hidden, true);

    const select = app.get('language-control').querySelector('select');
    select.value = 'fr';
    select.dispatchEvent(new Event('change'));
    assert.equal(report.hidden, true);
});

test('a rejected INI clears the earlier import status and preserves the mapping', async t => {
    const app = await setup(t, 'rejected-import-status');
    const mapping = 'Cross = KEY:J\n';
    await app.importFile('good.ini', mapping);
    assert.equal(app.get('status').textContent, 'Imported good.ini.');

    await app.importFile('bad.ini', 'Cross = KEY:UnsupportedKey\n');
    const report = app.get('import-report');
    assert.equal(report.children[0].textContent, 'Import rejected');
    assert.equal(report.focused, true);
    assert.equal(app.get('preview').value, mapping);
    assert.equal(app.get('status').textContent, '');

    const select = app.get('language-control').querySelector('select');
    select.value = 'fr';
    select.dispatchEvent(new Event('change'));
    assert.equal(report.children[0].textContent, translate('fr', 'importRejected'));
    assert.equal(app.get('status').textContent, '');
});

test('the import report is named by its translated heading', async t => {
    const app = await setup(t, 'report-name');
    const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
    const section = /<section\b[^>]*\bid="import-report"[^>]*>/u.exec(html)[0];
    assert.doesNotMatch(section, /\saria-label=/u);
    const labelledBy = /\saria-labelledby="([^"]+)"/u.exec(section)?.[1];
    assert.ok(labelledBy);
    for (const [text, heading] of [['NotAnAction = KEY:Space\n', 'Import rejected'], ['Cross = KEY:Space\n', 'Import read successfully']]) {
        await app.importFile('report.ini', text);
        const title = app.get('import-report').children[0];
        assert.equal(title.tagName, 'H2');
        assert.equal(title.textContent, heading);
        assert.equal(title.id, labelledBy);
    }
});

test('cancelling replacement preserves an earlier import report until replacement is confirmed', async t => {
    const app = await setup(t, 'cancel-existing');
    app.get('mappings').querySelector('.add-binding').click();
    await app.importFile('broken.ini', 'NotAnAction = KEY:Space\n');
    assert.equal(app.dialogOpens(), 0);
    assert.equal(app.get('import-report').hidden, false);
    assert.equal(app.get('import-report').children[0].textContent, 'Import rejected');
    assert.equal(app.get('import-report').focused, true);

    app.setDialogDecision('cancel');
    await app.importFile('valid.ini', 'Cross = KEY:Space\n');
    assert.equal(app.dialogOpens(), 1);
    assert.equal(app.get('import-report').children[0].textContent, 'Import rejected');
    assert.equal(app.get('preview').value, '');

    app.setDialogDecision('discard');
    await app.importFile('valid.ini', 'Cross = KEY:Space\n');
    assert.equal(app.dialogOpens(), 2);
    assert.equal(app.get('import-report').children[0].textContent, 'Import read successfully');
    assert.equal(app.get('preview').value, 'Cross = KEY:Space\n');
});

test('successful imports use the destination from a recognized profile filename', async t => {
    const app = await setup(t, 'import-profile');
    const titleId = app.get('profile-title-id');
    const preview = app.get('preview-name');
    const binding = 'Cross = KEY:X\n';
    await app.importFile('anyps5-input.PPSA00001.ini', binding);
    assert.equal(titleId.value, 'PPSA00001');
    assert.equal(preview.textContent, 'anyps5-input.PPSA00001.ini');

    await app.importFile('anyps5-input.PPSA00002.ini', 'Cross = invalid\n');
    assert.equal(titleId.value, 'PPSA00001');
    await app.importFile('anyps5-input.PPSA00003.backup.ini', binding);
    assert.equal(titleId.value, 'PPSA00001');

    app.get('mappings').querySelector('.add-binding').click();
    await app.importFile('anyps5-input.PPSA00004.ini', binding);
    assert.equal(app.dialogOpens(), 1);
    assert.equal(titleId.value, 'PPSA00001');

    app.setDialogDecision('discard');
    await app.importFile('anyps5-input.ini', binding);
    assert.equal(titleId.value, '');
    assert.equal(preview.textContent, 'anyps5-input.ini');
});

test('editing only the profile destination requires confirmation before reset', async t => {
    const app = await setup(t, 'reset-dirty-profile-destination');
    const binding = 'Cross = KEY:F\n';
    await app.importFile('anyps5-input.PPSA00001.ini', binding);
    const titleId = app.get('profile-title-id');
    titleId.value = 'PPSA00002';
    titleId.dispatchEvent(new Event('input'));
    assert.equal(app.get('preview-name').textContent, 'anyps5-input.PPSA00002.ini');

    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 1);
    assert.equal(titleId.value, 'PPSA00002');
    assert.equal(app.get('preview').value, binding);

    app.setDialogDecision('discard');
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 2);
    assert.equal(titleId.value, '');
    assert.equal(app.get('preview').value, '');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('copying the mapping leaves an edited profile destination unsaved', async t => {
    const app = await setup(t, 'copy-dirty-profile-destination');
    const binding = 'Cross = KEY:F\n';
    await app.importFile('anyps5-input.ini', binding);
    const titleId = app.get('profile-title-id');
    titleId.value = 'PPSA00002';
    titleId.dispatchEvent(new Event('input'));
    let copied;
    navigator.clipboard.writeText = async text => { copied = text; };
    app.get('copy').click();
    await setImmediate();
    assert.equal(copied, binding);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);

    const replacement = 'Square = KEY:J\n';
    await app.importFile('anyps5-input.PPSA00003.ini', replacement);
    assert.equal(app.dialogOpens(), 1);
    assert.equal(titleId.value, 'PPSA00002');
    assert.equal(app.get('preview').value, binding);

    app.setDialogDecision('discard');
    await app.importFile('anyps5-input.PPSA00003.ini', replacement);
    assert.equal(app.dialogOpens(), 2);
    assert.equal(titleId.value, 'PPSA00003');
    assert.equal(app.get('preview').value, replacement);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('importing the destination already entered applies without a discard prompt', async t => {
    const app = await setup(t, 'import-matches-edited-profile-destination');
    await app.importFile('anyps5-input.PPSA00001.ini', 'Cross = KEY:F\n');
    const titleId = app.get('profile-title-id');
    titleId.value = 'PPSA00002';
    titleId.dispatchEvent(new Event('input'));
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);

    const replacement = 'Square = KEY:J\n';
    await app.importFile('anyps5-input.PPSA00002.ini', replacement);
    assert.equal(app.dialogOpens(), 0);
    assert.equal(titleId.value, 'PPSA00002');
    assert.equal(app.get('preview').value, replacement);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

for (const filename of ['anyps5-input.PPSA00002.ini', 'profile.ini']) {
    test(`importing matching edits from ${filename} skips the discard prompt`, async t => {
        const storage = draftStorage();
        const app = await setup(t, 'import-match-' + filename, storage);
        await app.importFile('anyps5-input.ini', 'Cross = KEY:J\nMouseSensitivity = 2\n');
        changeValue(app.get('mappings').querySelectorAll('.binding select')[1], 'K');
        changeValue(app.get('profile-title-id'), 'PPSA00002', 'input');
        await app.importFile(filename, 'MouseSensitivity = 2\nCross = KEY:K\n');

        assert.equal(app.dialogOpens(), 0);
        assert.equal(app.get('preview').value, 'Cross = KEY:K\nMouseSensitivity = 2\n');
        assert.equal(app.get('profile-title-id').value, 'PPSA00002');
        const draft = JSON.parse(storage.getItem(draftKey));
        if (filename === 'profile.ini') {
            assert.equal(draft.mappingDirty, false);
            assert.equal(draft.titleDirty, true);
        } else assert.equal(draft, null);
    });
}

test('a matching preview still prompts before an import drops a duplicate binding', async t => {
    const app = await setup(t, 'import-duplicate-edit');
    const original = 'Cross = KEY:J\n';
    await app.importFile('anyps5-input.ini', original);
    const mappings = app.get('mappings');
    mappings.querySelector('[data-action="Cross"] .add-binding').click();
    changeValue(mappings.querySelectorAll('.binding select').at(-1), 'J');
    assert.equal(app.get('preview').value, original);
    await app.importFile('matching.ini', original);
    assert.equal(app.dialogOpens(), 1);
    assert.equal(mappings.querySelectorAll('.binding').length, 2);
});

test('importing a custom filename preserves the dirty profile destination', async t => {
    const app = await setup(t, 'import-keeps-dirty-profile-destination');
    await app.importFile('anyps5-input.PPSA00001.ini', 'Cross = KEY:F\n');
    const titleId = app.get('profile-title-id');
    titleId.value = 'PPSA00002';
    titleId.dispatchEvent(new Event('input'));

    const replacement = 'Square = KEY:J\n';
    await app.importFile('custom.ini', replacement);
    assert.equal(app.dialogOpens(), 0);
    assert.equal(titleId.value, 'PPSA00002');
    assert.equal(app.get('preview').value, replacement);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);

    titleId.value = 'PPSA00001';
    titleId.dispatchEvent(new Event('input'));
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('category searches match translated labels without changing key or kana distinctions', async t => {
    const app = await setup(t, 'localized-category-search');
    const language = app.get('language-control').querySelector('select');
    const search = app.get('search');
    const crossVisible = query => {
        changeValue(search, query, 'input');
        return !app.get('mappings').querySelector('[data-action="Cross"]').hidden;
    };

    changeValue(language, 'pt-BR');
    assert.equal(crossVisible('BOTOES PRINCIPAIS'), true);
    assert.equal(crossVisible('KEY:Spacé'), false);
    changeValue(language, 'ja');
    assert.equal(crossVisible('メインホ\u3099タン'), true);
    assert.equal(crossVisible('メインホタン'), false);
});

test('replacing a built-in search result keeps the new binding reachable until it has a value', async t => {
    const app = await setup(t, 'search-add');
    const search = app.get('search');
    search.value = 'F12';
    search.dispatchEvent(new Event('input'));
    const mappings = app.get('mappings');
    mappings.querySelector('[data-action="Screenshot"] .add-binding').click();
    const action = mappings.querySelector('[data-action="Screenshot"]');
    const value = action.querySelectorAll('select')[1];
    assert.equal(action.hidden, false);
    assert.equal(action.parentElement.hidden, false);
    assert.equal(document.activeElement, action.querySelectorAll('.dropdown-trigger')[1]);
    assert.equal(search.value, 'F12');
    assert.equal(app.get('download').disabled, true);

    value.value = 'K';
    value.dispatchEvent(new Event('change'));
    assert.equal(action.hidden, true);
    assert.equal(document.activeElement, search);
    assert.equal(app.get('download').disabled, false);
    assert.equal(app.get('preview').value, 'Screenshot = KEY:K\n');
});

test('an unfinished search result stays editable after visiting Configuration', async t => {
    const app = await setup(t, 'search-return');
    const search = app.get('search');
    const mappings = app.get('mappings');
    changeValue(search, 'F12', 'input');
    mappings.querySelector('[data-action="Screenshot"] .add-binding').click();
    viewLink('configuration').dispatchEvent(viewClick());
    changeValue(app.get('profile-title-id'), 'PPSA00042', 'input');
    assert.equal(app.get('download').disabled, true);
    app.get('back-controls').click();

    const action = mappings.querySelector('[data-action="Screenshot"]');
    assert.equal(search.value, 'F12');
    assert.equal(action.hidden, false);
    assert.equal(action.parentElement.hidden, false);
    changeValue(action.querySelectorAll('select')[1], 'K');
    assert.equal(action.hidden, true);
    assert.equal(app.get('download').disabled, false);
    assert.equal(app.get('preview').value, 'Screenshot = KEY:K\n');
});

test('a new input search ignores unfinished overrides from an earlier search', async t => {
    const app = await setup(t, 'search-new-query');
    const search = app.get('search');
    const mappings = app.get('mappings');
    changeValue(search, 'F12', 'input');
    mappings.querySelector('[data-action="Screenshot"] .add-binding').click();
    const action = mappings.querySelector('[data-action="Screenshot"]');
    search.focus();
    changeValue(search, 'Cross', 'input');
    assert.equal(action.hidden, true);
    changeValue(search, 'F12', 'input');
    assert.equal(action.hidden, true);
    changeValue(search, 'Screenshot', 'input');
    assert.equal(action.hidden, false);
});

for (const result of ['success', 'failure']) {
    test(`a late clipboard ${result} leaves a newer import saved`, async t => {
        const app = await setup(t, `late-copy-${result}`);
        const clipboard = Promise.withResolvers();
        const writes = [];
        navigator.clipboard.writeText = text => {
            writes.push(text);
            return clipboard.promise;
        };
        const preview = app.get('preview');
        preview.select = () => {};
        await app.importFile('first.ini', 'Cross = KEY:F\n');
        app.get('copy').click();
        assert.deepEqual(writes, ['Cross = KEY:F\n']);
        await app.importFile('second.ini', 'Cross = KEY:J\n');
        const status = app.get('status').textContent;

        if (result === 'success') clipboard.resolve();
        else clipboard.reject(new Error('Clipboard unavailable'));
        await setImmediate();

        assert.equal(preview.value, 'Cross = KEY:J\n');
        assert.equal(app.get('status').textContent, status);
        assert.equal(preview.focused, false);
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
    });
}

test('clipboard failure reports an unchanged valid empty configuration', async t => {
    const app = await setup(t, 'copy-empty-failure');
    viewLink('configuration').dispatchEvent(viewClick());
    const preview = app.get('preview');
    const writes = [];
    preview.select = () => {};
    navigator.clipboard.writeText = async text => {
        writes.push(text);
        throw new Error('Clipboard unavailable');
    };
    assert.equal(app.get('copy').disabled, false);
    app.get('copy').click();
    await setImmediate();

    assert.deepEqual(writes, ['']);
    assert.equal(app.get('status').textContent, translate('en', 'clipboardFailed'));
});

for (const result of ['success', 'failure']) {
    test(`a late clipboard ${result} ignores an invalidated empty configuration`, async t => {
        const app = await setup(t, `copy-empty-invalid-${result}`);
        viewLink('configuration').dispatchEvent(viewClick());
        const clipboard = Promise.withResolvers();
        const writes = [];
        navigator.clipboard.writeText = text => {
            writes.push(text);
            return clipboard.promise;
        };
        const preview = app.get('preview');
        const selections = [];
        preview.select = () => selections.push(preview.value);
        app.get('copy').click();
        assert.deepEqual(writes, ['']);
        inputSetting(app, 'LeftStickDeadzone').focus();
        editInputSetting(app, 'LeftStickDeadzone', '91');
        assert.equal(app.get('copy').disabled, true);
        assert.equal(preview.value, '');
        const status = app.get('status').textContent;
        const focus = document.activeElement;
        if (result === 'success') clipboard.resolve();
        else clipboard.reject(new Error('Clipboard unavailable'));
        await setImmediate();

        assert.deepEqual(selections, []);
        assert.equal(document.activeElement, focus);
        assert.equal(app.get('status').textContent, status);
    });
}

for (const scenario of ['edited', 'invalid', 'hidden', 'unchanged']) {
    test(`clipboard failure when the preview is ${scenario}`, async t => {
        const app = await setup(t, `copy-preview-${scenario}`);
        viewLink('configuration').dispatchEvent(viewClick());
        editInputSetting(app, 'LeftStickDeadzone', '20');
        const clipboard = Promise.withResolvers();
        const writes = [];
        navigator.clipboard.writeText = text => {
            writes.push(text);
            return clipboard.promise;
        };
        const preview = app.get('preview');
        const selections = [];
        preview.select = () => selections.push(preview.value);
        app.get('copy').click();
        assert.deepEqual(writes, ['LeftStickDeadzone = 20\n']);

        if (scenario === 'edited' || scenario === 'invalid') {
            inputSetting(app, 'LeftStickDeadzone').focus();
            editInputSetting(app, 'LeftStickDeadzone', scenario === 'edited' ? '40' : '91');
        } else if (scenario === 'hidden') {
            viewLink('controls').dispatchEvent(viewClick());
        }
        const focus = document.activeElement;
        const status = app.get('status').textContent;
        clipboard.reject(new Error('Clipboard unavailable'));
        await setImmediate();

        const fallback = scenario === 'unchanged';
        assert.deepEqual(selections, fallback ? writes : []);
        assert.equal(document.activeElement, fallback ? preview : focus);
        assert.equal(app.get('status').textContent, fallback ? translate('en', 'clipboardFailed') : status);
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
    });
}

test('a delayed clipboard success saves only the setting value sent to the clipboard', async t => {
    const app = await setup(t, 'copy-preview-success');
    viewLink('configuration').dispatchEvent(viewClick());
    editInputSetting(app, 'LeftStickDeadzone', '20');
    const clipboard = Promise.withResolvers();
    navigator.clipboard.writeText = () => clipboard.promise;
    app.get('copy').click();
    editInputSetting(app, 'LeftStickDeadzone', '40');
    const status = app.get('status').textContent;
    clipboard.resolve();
    await setImmediate();

    assert.equal(app.get('status').textContent, status);
    assert.equal(app.get('preview').value, 'LeftStickDeadzone = 40\n');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
    editInputSetting(app, 'LeftStickDeadzone', '20');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('a late clipboard failure leaves focus on a newer import report', async t => {
    const app = await setup(t, 'late-copy-report');
    const clipboard = Promise.withResolvers();
    navigator.clipboard.writeText = () => clipboard.promise;
    const preview = app.get('preview');
    preview.select = () => {};
    await app.importFile('first.ini', 'Cross = KEY:F\n');
    app.get('copy').click();
    await app.importFile('broken.ini', 'NotAnAction = KEY:Space\n');
    const status = app.get('status').textContent;

    clipboard.reject(new Error('Clipboard unavailable'));
    await setImmediate();

    assert.equal(document.activeElement, app.get('import-report'));
    assert.equal(preview.focused, false);
    assert.equal(app.get('status').textContent, status);
});

test('the import limit includes a file of exactly 1 MiB', async t => {
    const app = await setup(t, 'import-size-limit');
    await app.importFile('limit.ini', 'Cross = KEY:F\n'.padEnd(1024 * 1024));
    assert.equal(app.get('status').textContent, 'Imported limit.ini.');
});

for (const [failure, detail, size, read] of [
    ['size', 'INI files can be up to 1 MiB.', 1024 * 1024 + 1, () => assert.fail('Unexpected file read')],
    ['read', 'The file could not be read.', 1, () => { throw new Error('The file could not be read.'); }],
    ['encoding', 'The file must be valid UTF-8 text.', 1, () => Uint8Array.of(0xff).buffer]
]) {
    test(`an import ${failure} error follows the selected language`, async t => {
        const app = await setup(t, `import-language-${failure}`);
        const input = app.get('file');
        input.files = [{name: 'broken.ini', size, arrayBuffer: read}];
        input.dispatchEvent(new Event('change'));
        await setImmediate();

        const select = app.get('language-control').querySelector('select');
        changeValue(select, 'fr');
        const key = {size: 'fileTooLarge', encoding: 'invalidUtf8'}[failure];
        const message = key ? translate('fr', key) : detail;
        assert.equal(app.get('status').textContent, translate('fr', 'importFailed', {message}));
        changeValue(select, 'en');
        assert.equal(app.get('status').textContent, `Import failed: ${detail}`);
    });

    for (const result of ['success', 'failure']) {
        test(`a late clipboard ${result} preserves an import ${failure} error`, async t => {
            const app = await setup(t, `late-copy-import-${failure}-${result}`);
            const clipboard = Promise.withResolvers();
            navigator.clipboard.writeText = () => clipboard.promise;
            const preview = app.get('preview');
            preview.select = () => {};
            await app.importFile('first.ini', 'Cross = KEY:F\n');
            app.get('copy').click();
            const input = app.get('file');
            input.files = [{name: 'second.ini', size, arrayBuffer: read}];
            input.dispatchEvent(new Event('change'));
            await setImmediate();
            assert.equal(app.get('status').textContent, `Import failed: ${detail}`);

            if (result === 'success') clipboard.resolve();
            else clipboard.reject(new Error('Clipboard unavailable'));
            await setImmediate();

            assert.equal(app.get('status').textContent, `Import failed: ${detail}`);
            assert.equal(preview.focused, false);
            assert.equal(preview.value, 'Cross = KEY:F\n');
        });
    }
}

for (const [event, view, editor, staysOpen] of [
    ['hashchange', 'help', 'binding picker', false],
    ['popstate', 'configuration', 'binding picker', false],
    ['hashchange', 'controls', 'binding picker', true],
    ['popstate', 'help', 'language picker', true],
    ['hashchange', 'configuration', 'key capture', false],
    ['popstate', 'help', 'key capture', false],
    ['popstate', 'controls', 'key capture', true]
]) {
    test(`${event} to ${view} with ${editor} open`, async t => {
        const app = await setup(t, `view-${view}-${editor}`);
        const mappings = app.get('mappings');
        mappings.querySelector('[data-action="Cross"] .add-binding').click();
        const cross = mappings.querySelector('[data-action="Cross"]');
        changeValue(cross.querySelectorAll('select')[1], 'K');
        const capture = editor === 'key capture';
        const dialog = app.get(capture ? 'capture-dialog' : 'picker-dialog');
        const field = app.get(capture ? 'cancel-capture' : 'picker-search');
        if (capture) {
            cross.querySelectorAll('button').find(button => button.textContent === 'Capture').click();
        } else {
            const trigger = editor === 'language picker' ? app.get('settings') : cross.querySelectorAll('.dropdown-trigger')[1];
            trigger.setAttribute('aria-expanded', 'true');
            dialog.open = true;
            dialog.close = () => { dialog.open = false; };
        }
        assert.equal(dialog.open, true);
        field.focus();

        location.hash = '#' + view;
        window.dispatchEvent(new Event(event));

        assert.equal(viewLink(view).getAttribute('aria-current'), 'page');
        assert.equal(dialog.open, staysOpen);
        assert.equal(document.activeElement, staysOpen ? field : app.get('content'));
        assert.equal(app.get('preview').value, 'Cross = KEY:K\n');
        if (capture) {
            const key = Object.assign(new Event('keydown', {cancelable: true}), {code: 'KeyJ'});
            assert.equal(window.dispatchEvent(key), !staysOpen);
            assert.equal(app.get('preview').value, staysOpen ? 'Cross = KEY:J\n' : 'Cross = KEY:K\n');
        }
    });
}

for (const [event, focus] of [
    ['popstate', 'preview'],
    ['hashchange', 'body'],
    ['popstate', 'settings']
]) {
    test(`returning to Controls via ${event} with focus on ${focus}`, async t => {
        const app = await setup(t, `controls-history-${focus}`);
        viewLink('configuration').dispatchEvent(viewClick());
        const preview = app.get('preview');
        preview.remove();
        app.get('configuration').append(preview);
        preview.focus();

        location.hash = '#controls';
        window.dispatchEvent(new Event(event));
        if (focus === 'body') document.body.focus();
        if (focus === 'settings') app.get('settings').focus();
        await setImmediate();

        assert.equal(app.get('configuration').hidden, true);
        assert.ok(document.activeElement === app.get(focus === 'settings' ? 'settings' : 'content'));
    });
}

for (const [event, view, state] of [
    ['hashchange', 'help', 'lost focus'],
    ['popstate', 'configuration', 'lost focus'],
    ['hashchange', 'configuration', 'focused option'],
    ['popstate', 'help', 'closed picker']
]) {
    test(`language search after ${event} to ${view} with ${state}`, async t => {
        const app = await setup(t, `language-search-${view}-${state}`);
        const picker = app.get('picker-dialog');
        const search = app.get('picker-search');
        app.get('settings').setAttribute('aria-expanded', 'true');
        picker.open = true;
        search.value = 'e';
        search.focus();

        location.hash = '#' + view;
        window.dispatchEvent(new Event(event));
        let expected = search;
        if (state === 'focused option') {
            expected = document.createElement('button');
            app.get('picker-options').append(expected);
            expected.focus();
        } else {
            document.body.focus();
            if (state === 'closed picker') {
                picker.open = false;
                expected = document.body;
            }
        }
        await setImmediate();

        assert.ok(document.activeElement === expected);
        assert.equal(search.value, 'e');
    });
}

test('skip to content focuses the current view without navigating away from it', async t => {
    const app = await setup(t, 'skip-content');
    location.hash = '#configuration';
    window.dispatchEvent(new Event('hashchange'));
    const content = app.get('content');
    content.scrollIntoView = t.mock.fn();
    const click = Object.assign(new Event('click', {cancelable: true}), {button: 0});

    app.get('skip-content').dispatchEvent(click);

    assert.equal(click.defaultPrevented, true);
    assert.equal(document.activeElement, content);
    assert.equal(content.scrollIntoView.mock.callCount(), 1);
    assert.equal(location.hash, '#configuration');
    assert.equal(app.get('configuration').hidden, false);
});

test('pointer edits keep a filtered chord visible when the browser leaves focus outside the picker', async t => {
    const app = await setup(t, 'search-chord-pointer');
    await app.importFile('input.ini', 'Screenshot = PAD:L1+R1\n');
    const search = app.get('search');
    search.value = 'PAD:L1+R1';
    search.dispatchEvent(new Event('input'));
    const action = app.get('mappings').querySelector('[data-action="Screenshot"]');
    const picker = action.querySelector('.chord-picker');
    picker.open = true;

    for (const name of ['R1', 'L2']) {
        app.get('mappings').focus();
        const input = picker.querySelectorAll('input').find(item => item.value === name);
        input.checked = !input.checked;
        const change = new Event('change', {bubbles: true});
        Object.defineProperty(change, 'target', {value: input});
        picker.querySelector('.chord-buttons').dispatchEvent(change);
        assert.equal(action.hidden, false);
        assert.ok(document.activeElement === input);
    }
    assert.equal(app.get('preview').value, 'Screenshot = PAD:L1+L2\n');
    picker.open = false;
    picker.dispatchEvent(new Event('toggle'));
    assert.equal(action.hidden, true);
    assert.ok(document.activeElement === search);
});

test('a chord search result stays visible while changing its buttons in the open picker', async t => {
    const app = await setup(t, 'search-edit-chord');
    await app.importFile('input.ini', 'Screenshot = PAD:L1+R1\n');
    const search = app.get('search');
    search.value = 'PAD:L1+R1';
    search.dispatchEvent(new Event('input'));
    const action = app.get('mappings').querySelector('[data-action="Screenshot"]');
    const picker = action.querySelector('.chord-picker');
    const r1 = picker.querySelectorAll('input').find(input => input.value === 'R1');
    picker.open = true;
    r1.focus();
    r1.checked = false;
    picker.querySelector('.chord-buttons').dispatchEvent(new Event('change'));
    assert.equal(action.hidden, false);
    assert.equal(app.get('preview').value, 'Screenshot = PAD:L1\n');

    picker.querySelector('summary').focus();
    picker.open = false;
    picker.dispatchEvent(new Event('toggle'));
    assert.equal(action.hidden, true);
    assert.equal(document.activeElement, search);
});

test('new pad bindings can switch Turbo on and off without losing the key or mouse button', async t => {
    const app = await setup(t, 'edit-turbo');
    const cross = () => app.get('mappings').querySelector('[data-action="Cross"]');
    cross().querySelector('.add-binding').click();
    const row = cross().querySelector('.binding');
    const [type, key] = row.querySelectorAll('select');
    assert.deepEqual(type.children.slice(1).map(option => option.value), ['KEY', 'MOUSE', 'WHEEL', 'TURBO KEY', 'TURBO MOUSE']);
    changeValue(key, 'V');
    changeValue(type, 'TURBO KEY');
    assert.equal(app.get('preview').value, 'Cross = TURBO KEY:V\n');
    changeValue(type, 'KEY');
    assert.equal(app.get('preview').value, 'Cross = KEY:V\n');
    changeValue(type, 'TURBO MOUSE');
    assert.equal(app.get('download').disabled, true);
    changeValue(row.querySelectorAll('select')[1], 'Right');
    assert.equal(app.get('preview').value, 'Cross = TURBO MOUSE:Right\n');
    changeValue(type, 'MOUSE');
    assert.equal(app.get('preview').value, 'Cross = MOUSE:Right\n');
    changeValue(type, 'TURBO MOUSE');
    assert.equal(app.get('preview').value, 'Cross = TURBO MOUSE:Right\n');
    changeValue(type, 'WHEEL');
    assert.equal(app.get('download').disabled, true);
    changeValue(row.querySelectorAll('select')[1], 'Up');
    assert.equal(app.get('preview').value, 'Cross = WHEEL:Up\n');
});

test('stick directions and emulator shortcuts have no Turbo choices', async t => {
    const app = await setup(t, 'turbo-unavailable');
    await app.importFile('anyps5-input.ini', 'LeftStickLeft = KEY:J\nScreenshot = PAD:Cross\n');
    const rows = app.get('mappings').querySelectorAll('.binding');
    assert.equal(rows.length, 2);
    for (const row of rows) {
        assert.ok(!row.querySelector('select').children.some(option => option.value.startsWith('TURBO')));
    }
});

test('imported Turbo bindings keep their mode during value edits', async t => {
    const app = await setup(t, 'import-turbo');
    await app.importFile('anyps5-input.ini', 'Cross = KEY:F\nCross = TURBO KEY:F\n');
    const [held, turbo] = app.get('mappings').querySelector('[data-action="Cross"]').querySelectorAll('.binding');
    const [type, value] = turbo.querySelectorAll('select');
    assert.equal(type.value, 'TURBO KEY');
    assert.ok(!type.children.some(option => option.value === 'TURBO WHEEL'));
    assert.equal(turbo.querySelector('.dropdown-value').textContent, 'TURBO KEY');
    assert.equal(held.querySelector('.dropdown-value').textContent, 'KEY');
    assert.ok(held.querySelector('select').children.some(option => option.value === 'WHEEL'));

    value.value = 'Z';
    value.dispatchEvent(new Event('change'));
    assert.equal(app.get('download').disabled, false);
    assert.equal(app.get('preview').value, 'Cross = KEY:F\nCross = TURBO KEY:Z\n');
});

test('controller overrides can be added, edited, disabled and inherited alongside imported settings', async t => {
    const app = await setup(t, 'controller-remaps');
    const control = name => {
        const row = app.get('controller-remaps').children.find(item => item.querySelector('span').textContent === `SDLButton:${name}`);
        assert.ok(row, name);
        return row.querySelector('select');
    };
    const assign = (name, destination) => {
        const select = control(name);
        select.value = destination;
        select.dispatchEvent(new Event('change'));
    };
    const settings = 'Square = KEY:J\nMouseSensitivity = 2\n';
    await app.importFile('game.ini', settings + 'SDLButton:b = Cross\n');
    assert.equal(control('b').value, 'Cross');
    assert.equal(control('a').value, '');
    assign('a', 'Circle');
    assign('b', 'None');
    assert.equal(app.get('preview').value, settings + 'SDLButton:b = None\nSDLButton:a = Circle\n');
    assign('b', '');
    assert.equal(app.get('preview').value, settings + 'SDLButton:a = Circle\n');
    await app.importFile('empty.ini', '');
    assert.equal(app.dialogOpens(), 1);
    assert.equal(control('a').value, 'Circle');
    app.setDialogDecision('discard');
    app.get('reset').click();
    await setImmediate();
    assert.equal(control('a').value, '');
    assert.equal(app.get('preview').value, '');
});

test('stick and trigger overrides can be imported, edited and inherited', async t => {
    const app = await setup(t, 'axis-remaps');
    const control = name => app.get('axis-remaps').children.find(item => item.querySelector('span').textContent === `SDLAxis:${name}`).querySelector('select');
    const assign = (name, destination) => {
        const select = control(name);
        select.value = destination;
        select.dispatchEvent(new Event('change'));
    };
    await app.importFile('game.ini', 'SDLButton:a = Circle\nSDLAxis:righty = -RightStickY\n');
    assert.equal(control('righty').value, '-RightStickY');
    assert.equal(control('leftx').value, '');
    assert.ok(control('lefttrigger').children.some(option => option.value === 'Cross'));
    assert.ok(!control('leftx').children.some(option => option.value === 'Cross'));
    assign('lefttrigger', 'R2');
    assign('righty', 'None');
    assert.equal(app.get('preview').value, 'SDLButton:a = Circle\nSDLAxis:righty = None\nSDLAxis:lefttrigger = R2\n');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
    assign('lefttrigger', '');
    assign('righty', '');
    assert.equal(app.get('preview').value, 'SDLButton:a = Circle\n');
    app.setDialogDecision('discard');
    assign('leftx', '-LeftStickX');
    app.get('reset').click();
    await setImmediate();
    assert.equal(control('leftx').value, '');
    assert.equal(app.get('preview').value, '');
});

test('controller slot scopes display independent remaps and preserve them when editing', async t => {
    const app = await setup(t, 'controller-slot-remaps');
    await app.importFile('game.ini', 'SDLButton:a = Cross\nSDLButton:P2:a = Circle\nSDLAxis:P2:righty = -RightStickY\n');
    const scope = app.get('controller-remap-scope');
    const control = (rows, name) => app.get(rows).children.find(item => item.querySelector('span').textContent === name).querySelector('select');
    assert.equal(control('controller-remaps', 'SDLButton:a').value, 'Cross');
    scope.value = 'P2';
    scope.dispatchEvent(new Event('change'));
    assert.equal(control('controller-remaps', 'SDLButton:P2:a').value, 'Circle');
    const axis = control('axis-remaps', 'SDLAxis:P2:righty');
    assert.equal(axis.value, '-RightStickY');
    axis.value = 'None';
    axis.dispatchEvent(new Event('change'));
    assert.equal(app.get('preview').value, 'SDLButton:a = Cross\nSDLButton:P2:a = Circle\nSDLAxis:P2:righty = None\n');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
    scope.value = 'P4';
    scope.dispatchEvent(new Event('change'));
    assert.equal(control('controller-remaps', 'SDLButton:P4:a').value, '');
    assert.equal(control('axis-remaps', 'SDLAxis:P4:righty').value, '');
});

test('player remaps show all-controller assignments without creating overrides', async t => {
    const app = await setup(t, 'player-remap-hints');
    const ini = 'SDLButton:a = Circle\nSDLAxis:righty = -RightStickY\nSDLAxis:lefttrigger = None\n';
    await app.importFile('anyps5-input.ini', ini);
    const scope = app.get('controller-remap-scope');
    const buttons = app.get('controller-remaps');
    const axes = app.get('axis-remaps');
    assert.equal(buttons.querySelector('.hint'), null);
    assert.equal(axes.querySelector('.hint'), null);

    changeValue(scope, 'P2');
    const row = (rows, name) => rows.children.find(item => item.querySelector('span').textContent === name);
    for (const [rows, name, destination] of [
        [buttons, 'SDLButton:P2:a', 'Circle'],
        [axes, 'SDLAxis:P2:righty', '-RightStickY'],
        [axes, 'SDLAxis:P2:lefttrigger', 'None']
    ]) {
        const remap = row(rows, name);
        const select = remap.querySelector('select');
        const hint = remap.querySelector('.hint');
        assert.equal(hint?.textContent, `All controllers: \u2066${destination}\u2069`);
        assert.equal(select.getAttribute('aria-labelledby'), remap.querySelector('span').id);
        assert.equal(select.getAttribute('aria-describedby'), hint.id);
        assert.equal(select.value, '');
    }
    assert.equal(row(buttons, 'SDLButton:P2:b').querySelector('.hint'), null);
    assert.equal(app.get('preview').value, ini);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);

    const button = row(buttons, 'SDLButton:P2:a').querySelector('select');
    changeValue(button, 'None');
    assert.match(app.get('preview').value, /SDLButton:P2:a = None\n/u);
    changeValue(button, '');
    assert.equal(app.get('preview').value, ini);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('player hints follow changes to the all-controller mapping and interface language', async t => {
    const app = await setup(t, 'player-remap-hint-updates');
    const scope = app.get('controller-remap-scope');
    const buttons = app.get('controller-remaps');
    await app.importFile('anyps5-input.ini', 'SDLButton:a = Circle\nSDLButton:P4:a = Cross\n');
    changeValue(buttons.querySelector('select'), 'Cross');
    changeValue(scope, 'P4');
    changeValue(app.get('language-control').querySelector('select'), 'de');
    assert.equal(buttons.querySelector('.hint')?.textContent, 'Alle Controller: \u2066Cross\u2069');
    assert.equal(buttons.querySelector('select').value, 'Cross');
    assert.equal(app.get('preview').value, 'SDLButton:a = Cross\nSDLButton:P4:a = Cross\n');

    changeValue(scope, '');
    changeValue(buttons.querySelector('select'), '');
    changeValue(scope, 'P4');
    assert.equal(buttons.querySelector('.hint'), null);
    assert.equal(buttons.querySelector('select').value, 'Cross');
    assert.equal(app.get('preview').value, 'SDLButton:P4:a = Cross\n');
});

test('restoring an imported controller override clears the discard prompt', async t => {
    const app = await setup(t, 'restored-controller-remap');
    await app.importFile('anyps5-input.ini', 'SDLButton:a = Circle\nSDLButton:b = Cross\n');
    const rows = app.get('controller-remaps').children;
    const override = rows.find(row => row.querySelector('span').textContent === 'SDLButton:a').querySelector('select');

    override.value = '';
    override.dispatchEvent(new Event('change'));
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);

    override.value = 'Circle';
    override.dispatchEvent(new Event('change'));
    app.get('reset').click();
    await setImmediate();

    assert.equal(app.dialogOpens(), 0);
    assert.equal(app.get('preview').value, '');
});

for (const {name, original, restored, prompts} of [
    {
        name: 'restoring a binding after another action does not prompt for discard',
        original: 'Cross = KEY:F10\nCircle = KEY:F11\n',
        restored: 'Cross = KEY:F10\nCircle = KEY:F11\n',
        prompts: 0
    },
    {
        name: 'reordering alternatives for the same action still prompts for discard',
        original: 'Cross = KEY:F10\nCross = KEY:F12\nCircle = KEY:F11\n',
        restored: 'Cross = KEY:F12\nCross = KEY:F10\nCircle = KEY:F11\n',
        prompts: 1
    }
]) {
    test(name, async t => {
        const app = await setup(t, 'restore-binding-' + prompts);
        await app.importFile('anyps5-input.ini', original);
        const cross = () => app.get('mappings').querySelector('[data-action="Cross"]');
        cross().querySelector('.binding').children.at(-1).click();
        cross().querySelector('.add-binding').click();
        const replacement = cross().querySelectorAll('.binding').at(-1).querySelectorAll('select')[1];
        replacement.value = 'F10';
        replacement.dispatchEvent(new Event('change'));
        assert.equal(app.get('preview').value, restored);

        app.get('reset').click();
        await setImmediate();
        assert.equal(app.dialogOpens(), prompts);
        assert.equal(app.get('preview').value, prompts ? restored : '');
    });
}

function inputSetting(app, name) {
    const row = app.get('input-setting-values').children.find(item => item.querySelector('span').textContent === name);
    assert.ok(row, name);
    return row.querySelector('input') ?? row.querySelector('select');
}

function editInputSetting(app, name, value) {
    const field = inputSetting(app, name);
    field.value = value;
    field.dispatchEvent(new Event(field.tagName === 'SELECT' ? 'change' : 'input'));
}

test('settings can be added, validated, and removed without touching bindings', async t => {
    const app = await setup(t, 'edit-input-settings');
    assert.deepEqual(app.get('input-setting-values').children.map(row => row.querySelector('span').textContent),
        settingDefinitions.map(setting => setting.name));
    const original = 'Cross = KEY:J\nSDLButton:b = Cross\n';
    await app.importFile('anyps5-input.ini', original);
    editInputSetting(app, 'LeftStickDeadzone', '12');
    assert.equal(app.get('preview').value, 'Cross = KEY:J\nLeftStickDeadzone = 12\nSDLButton:b = Cross\n');
    editInputSetting(app, 'LeftStickDeadzone', '91');
    assert.equal(app.get('preview').value, '');
    assert.equal(app.get('copy').disabled, true);
    assert.equal(app.get('download').disabled, true);
    assert.equal(inputSetting(app, 'LeftStickDeadzone').getAttribute('aria-invalid'), 'true');
    assert.match(app.get('validation').querySelector('li').textContent, /whole percentage from 0 to 90/u);
    editInputSetting(app, 'LeftStickDeadzone', '');
    assert.equal(inputSetting(app, 'LeftStickDeadzone').getAttribute('aria-invalid'), 'false');
    assert.equal(app.get('copy').disabled, false);
    assert.equal(app.get('download').disabled, false);
    assert.equal(app.get('preview').value, original);
});

test('settings preserve imported spellings and keep edits across locale changes', async t => {
    const app = await setup(t, 'localized-input-settings');
    const original = 'LeftStickDeadzone = -00\nMouseSensitivity = 1e0\nMouseStickTarget = RIGHT\nToggleActions = r2 ,cross, R2\n';
    await app.importFile('anyps5-input.PPSA01234.ini', original);
    assert.equal(app.get('profile-title-id').value, 'PPSA01234');
    assert.equal(inputSetting(app, 'MouseSensitivity').value, '1e0');
    assert.equal(inputSetting(app, 'MouseStickTarget').value, 'Right');
    assert.equal(app.get('preview').value, original);
    editInputSetting(app, 'MouseStickTarget', 'Left');
    editInputSetting(app, 'ToggleActions', 'R2, L1');
    const select = app.get('language-control').querySelector('select');
    select.value = 'ar-EG';
    select.dispatchEvent(new Event('change'));
    assert.equal(document.documentElement.dir, 'rtl');
    assert.equal(inputSetting(app, 'MouseSensitivity').dir, 'ltr');
    assert.equal(inputSetting(app, 'MouseStickTarget').value, 'Left');
    assert.equal(inputSetting(app, 'ToggleActions').value, 'R2, L1');
    const expected = 'LeftStickDeadzone = -00\nMouseSensitivity = 1e0\nMouseStickTarget = Left\nToggleActions = R2, L1\n';
    assert.equal(app.get('preview').value, expected);
    let copied = '';
    navigator.clipboard.writeText = async text => { copied = text; };
    app.get('copy').click();
    await setImmediate();
    assert.equal(copied, expected);
});

test('Arabic editor digits export the equivalent ASCII numbers', async t => {
    const app = await setup(t, 'localized-numeric-digits');
    const select = app.get('language-control').querySelector('select');
    select.value = 'ar-EG';
    select.dispatchEvent(new Event('change'));

    const numbers = new Intl.NumberFormat('ar-EG', {useGrouping: false});
    const wanted = [
        ['LeftStickDeadzone', 12],
        ['MouseSensitivity', 1.5],
        ['TurboRateHz', 15]
    ];
    for (const [name, value] of wanted) {
        const localized = numbers.format(value);
        assert.notEqual(localized, String(value));
        editInputSetting(app, name, localized);
    }

    const expected = wanted.map(([name, value]) => name + ' = ' + value + '\n').join('');
    assert.equal(app.get('preview').value, expected);
    assert.equal(app.get('download').disabled, false);
    assert.equal(app.get('copy').disabled, false);

    editInputSetting(app, 'LeftStickDeadzone', numbers.format(90.5));
    assert.equal(inputSetting(app, 'LeftStickDeadzone').getAttribute('aria-invalid'), 'true');
    assert.equal(app.get('download').disabled, true);
    editInputSetting(app, 'LeftStickDeadzone', '12');
    editInputSetting(app, 'MouseSensitivity', '1.5');
    editInputSetting(app, 'TurboRateHz', '15');
    assert.equal(app.get('preview').value, expected);

    await app.importFile('localized-digits.ini', 'MouseSensitivity = ' + numbers.format(1.5) + '\n');
    assert.equal(app.get('import-report').children[0].textContent, translate('ar-EG', 'importRejected'));
    assert.equal(app.get('preview').value, expected);

    let copied = '';
    navigator.clipboard.writeText = async text => { copied = text; };
    app.get('copy').click();
    await setImmediate();
    assert.equal(copied, expected);
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 0);
    assert.equal(app.get('preview').value, '');
});

test('numeric edits accept the editor language decimal separator', async t => {
    const app = await setup(t, 'localized-decimal-settings');
    editInputSetting(app, 'MouseSensitivity', '1,5');
    assert.equal(app.get('download').disabled, true);

    const select = app.get('language-control').querySelector('select');
    select.value = 'fr';
    select.dispatchEvent(new Event('change'));
    editInputSetting(app, 'MouseSensitivity', '1,5');
    const expected = 'MouseSensitivity = 1.5\n';
    assert.equal(app.get('preview').value, expected);
    assert.equal(app.get('download').disabled, false);

    await app.importFile('localized.ini', 'MouseSensitivity = 1,5\n');
    assert.equal(app.get('import-report').children[0].textContent, translate('fr', 'importRejected'));
    assert.equal(app.get('preview').value, expected);

    for (const value of ['1,5.0', '11,1']) {
        editInputSetting(app, 'MouseSensitivity', value);
        assert.equal(inputSetting(app, 'MouseSensitivity').getAttribute('aria-invalid'), 'true');
        assert.equal(app.get('download').disabled, true);
    }
});

test('setting hints give the accepted range and built-in value in the interface language', async t => {
    const app = await setup(t, 'input-setting-hints');
    const hint = name => {
        const row = app.get('input-setting-values').children.find(item => item.querySelector('span').textContent === name);
        return row.children.find(child => child.className === 'hint');
    };
    assert.equal(hint('MouseCurve').textContent, '\u20660.2–5\u2069 · Built-in: 1');
    assert.equal(inputSetting(app, 'MouseCurve').getAttribute('aria-describedby'), `${hint('MouseCurve').id} input-settings-help`);
    const curveName = app.get('input-setting-values').children.find(item => item.querySelector('span').textContent === 'MouseCurve').querySelector('span');
    assert.equal(inputSetting(app, 'MouseCurve').getAttribute('aria-labelledby'), curveName.id);
    assert.equal(hint('MouseSensitivity').textContent, '\u20660 < x ≤ 10\u2069 · Built-in: 1');
    for (const [value, invalid] of [['0', 'true'], ['0.001', 'false'], ['10', 'false'], ['10.001', 'true']]) {
        editInputSetting(app, 'MouseSensitivity', value);
        assert.equal(inputSetting(app, 'MouseSensitivity').getAttribute('aria-invalid'), invalid, value);
    }
    editInputSetting(app, 'MouseSensitivity', '');
    assert.equal(hint('MouseStickTarget').textContent, 'Built-in: Right');
    assert.equal(hint('ToggleActions'), undefined);
    assert.equal(inputSetting(app, 'ToggleActions').getAttribute('aria-describedby'), 'input-settings-help');
    const select = app.get('language-control').querySelector('select');
    select.value = 'fr';
    select.dispatchEvent(new Event('change'));
    assert.equal(hint('LeftStickDeadzone').textContent, '\u20660–90\u2069 · Par défaut : 0');
});

test('reset ignores restored settings order but prompts for an invalid draft', async t => {
    const app = await setup(t, 'restored-input-settings');
    const original = 'LeftStickDeadzone = 12\nMouseSensitivity = 2\n';
    await app.importFile('anyps5-input.ini', original);

    editInputSetting(app, 'LeftStickDeadzone', '91');
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 1);
    assert.equal(inputSetting(app, 'LeftStickDeadzone').value, '91');

    editInputSetting(app, 'LeftStickDeadzone', '');
    editInputSetting(app, 'LeftStickDeadzone', '12');
    assert.equal(app.get('preview').value, original);
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 1);
    assert.equal(app.get('preview').value, '');
});

test('invalid imports and canceled resets preserve edited settings', async t => {
    const app = await setup(t, 'input-settings-reset');
    editInputSetting(app, 'MouseDecayMs', '50');
    await app.importFile('anyps5-input.ini', 'MouseDecayMs = 0\n');
    assert.equal(app.get('import-report').hidden, false);
    assert.equal(inputSetting(app, 'MouseDecayMs').value, '50');
    assert.equal(app.get('preview').value, 'MouseDecayMs = 50\n');
    app.get('reset').click();
    await setImmediate();
    assert.equal(app.dialogOpens(), 1);
    assert.equal(inputSetting(app, 'MouseDecayMs').value, '50');
    app.setDialogDecision('discard');
    app.get('reset').click();
    await setImmediate();
    assert.equal(inputSetting(app, 'MouseDecayMs').value, '');
    assert.equal(app.get('preview').value, '');
});

const draftKey = 'anyps5-controls-draft';

function draftStorage(initial) {
    const data = new Map(initial === undefined ? [] : [[draftKey, initial]]);
    return {
        getItem(name) { return data.get(name) ?? null; },
        setItem(name, value) { data.set(name, value); },
        removeItem(name) { data.delete(name); }
    };
}

function changeValue(control, value, event = 'change') {
    control.value = value;
    control.dispatchEvent(new Event(event));
}

function mouseSensitivity(app) {
    return app.get('input-setting-values').querySelectorAll('input').find(input =>
        input.getAttribute('aria-labelledby') === 'setting-MouseSensitivity-label');
}

function storedConfiguration(titleId = 'PPSA01234') {
    return JSON.stringify({
        version: 1, titleId, entries: [{action: 'Cross', type: 'KEY', value: 'V'}],
        settings: [{name: 'MouseSensitivity', value: '2'}],
        controllerRemaps: [{button: 'a', destination: 'Circle'}],
        axisRemaps: [{axis: 'lefty', destination: '-LeftStickY'}], mappingDirty: true, titleDirty: true
    });
}

test('reloading restores the draft without changing its bindings, settings, remaps or title ID', async t => {
    const storage = draftStorage();
    await t.test('edit all five parts', async sub => {
        const app = await setup(sub, 'draft-edit', storage);
        await app.importFile('anyps5-input.PPSA00001.ini', 'Cross = KEY:J\n');
        assert.equal(storage.getItem(draftKey), null);
        const binding = app.get('mappings').querySelector('[data-action="Cross"]').querySelectorAll('select')[1];
        changeValue(binding, 'V');
        changeValue(mouseSensitivity(app), '2', 'input');
        changeValue(app.get('controller-remaps').querySelectorAll('select')[0], 'Circle');
        changeValue(app.get('axis-remaps').querySelectorAll('select')[1], '-LeftStickY');
        changeValue(app.get('profile-title-id'), 'PPSA01234', 'input');
        const {savedMapping, savedTitleId, ...draft} = JSON.parse(storage.getItem(draftKey));
        assert.deepEqual(draft, JSON.parse(storedConfiguration()));
        assert.equal(typeof savedMapping, 'string');
        assert.equal(savedTitleId, 'PPSA00001');
    });
    await t.test('recover and download', async sub => {
        const before = storage.getItem(draftKey);
        const app = await setup(sub, 'draft-restore', storage);
        assert.equal(app.get('draft-dialog').open, true);
        assert.equal(app.get('draft-dialog').dispatchEvent(new Event('cancel', {cancelable: true})), false);
        assert.equal(storage.getItem(draftKey), before);
        assert.equal(app.get('preview').value, '');
        app.get('restore-draft').click();
        assert.equal(app.get('draft-dialog').open, false);
        assert.equal(app.get('profile-title-id').value, 'PPSA01234');
        assert.equal(app.get('preview-name').textContent, 'anyps5-input.PPSA01234.ini');
        assert.equal(app.get('preview').value, 'Cross = KEY:V\nMouseSensitivity = 2\nSDLButton:a = Circle\nSDLAxis:lefty = -LeftStickY\n');
        assert.equal(document.activeElement, app.get('content'));
        assert.equal(app.get('status').textContent, 'Unsaved draft restored.');
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
        app.get('download').click();
        assert.equal(storage.getItem(draftKey), null);
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
    });
    await t.test('downloaded draft is not offered again', async sub => {
        const app = await setup(sub, 'draft-downloaded-reload', storage);
        assert.equal(app.get('draft-dialog').open, undefined);
    });
});

test('undoing recovered edits clears the draft only after the mapping and title match the import', async t => {
    const storage = draftStorage();
    const original = 'Cross = KEY:J\nMouseSensitivity = 2\n';
    await t.test('edit an imported profile', async sub => {
        const app = await setup(sub, 'draft-undo-edit', storage);
        await app.importFile('anyps5-input.PPSA00001.ini', original);
        changeValue(mouseSensitivity(app), '3', 'input');
        changeValue(app.get('profile-title-id'), 'PPSA00002', 'input');
    });
    await t.test('restore and undo the setting', async sub => {
        const app = await setup(sub, 'draft-undo-setting', storage);
        app.get('restore-draft').click();
        changeValue(mouseSensitivity(app), '2', 'input');
        assert.equal(app.get('preview').value, original);
        assert.equal(JSON.parse(storage.getItem(draftKey)).mappingDirty, false);
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
    });
    await t.test('restore and undo the title ID', async sub => {
        const app = await setup(sub, 'draft-undo-title', storage);
        app.get('restore-draft').click();
        changeValue(app.get('profile-title-id'), 'PPSA00001', 'input');
        assert.equal(storage.getItem(draftKey), null);
        assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
        app.get('reset').click();
        await setImmediate();
        assert.equal(app.dialogOpens(), 0);
    });
});

test('restoring a title-only draft retains a TURBO binding and an axis remap', async t => {
    const storage = draftStorage();
    const ini = 'Cross = TURBO KEY:J\nCircle = KEY:K\nSDLAxis:righty = -RightStickY\n';
    await t.test('import and change only the title ID', async sub => {
        const app = await setup(sub, 'draft-turbo-edit', storage);
        await app.importFile('anyps5-input.PPSA00001.ini', ini);
        changeValue(app.get('profile-title-id'), 'PPSA01234', 'input');
        const draft = JSON.parse(storage.getItem(draftKey));
        assert.equal(draft.mappingDirty, false);
        assert.equal(draft.entries[0].mode, 'TURBO');
    });
    await t.test('restore the title and preserve the exported bindings', async sub => {
        const app = await setup(sub, 'draft-turbo-restore', storage);
        app.get('restore-draft').click();
        assert.equal(app.get('preview-name').textContent, 'anyps5-input.PPSA01234.ini');
        assert.equal(app.get('preview').value, ini);
        app.get('download').click();
        assert.equal(storage.getItem(draftKey), null);
    });
});

test('a draft stored without axis remaps is still offered and restored', async t => {
    const data = JSON.parse(storedConfiguration());
    delete data.axisRemaps;
    const app = await setup(t, 'draft-without-axis-remaps', draftStorage(JSON.stringify(data)));
    assert.equal(app.get('draft-dialog').open, true);
    app.get('restore-draft').click();
    assert.equal(app.get('preview').value, 'Cross = KEY:V\nMouseSensitivity = 2\nSDLButton:a = Circle\n');
});

test('discarding the startup draft removes it and keeps a clean editor', async t => {
    const storage = draftStorage(storedConfiguration());
    const app = await setup(t, 'draft-discard', storage);
    assert.equal(app.get('draft-dialog').open, true);
    app.get('discard-draft').click();
    assert.equal(app.get('draft-dialog').open, false);
    assert.equal(app.get('preview').value, '');
    assert.equal(app.get('profile-title-id').value, '');
    assert.equal(storage.getItem(draftKey), null);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), true);
});

test('reloading restores shared and player-specific remaps of the same button', async t => {
    const storage = draftStorage();
    await t.test('edit a player override and a setting', async sub => {
        const app = await setup(sub, 'draft-player-edit', storage);
        await app.importFile('anyps5-input.ini', 'SDLButton:a = Cross\nSDLButton:P4:a = None\n');
        changeValue(app.get('controller-remap-scope'), 'P2');
        changeValue(app.get('controller-remaps').querySelectorAll('select')[0], 'Circle');
        changeValue(mouseSensitivity(app), '2', 'input');
    });
    await t.test('restore all three scopes and the setting', async sub => {
        const app = await setup(sub, 'draft-player-restore', storage);
        assert.equal(app.get('draft-dialog').open, true);
        app.get('restore-draft').click();
        assert.equal(app.get('preview').value, 'MouseSensitivity = 2\nSDLButton:a = Cross\nSDLButton:P4:a = None\nSDLButton:P2:a = Circle\n');
        changeValue(app.get('controller-remap-scope'), 'P2');
        assert.equal(app.get('controller-remaps').querySelectorAll('select')[0].value, 'Circle');
    });
});

test('reloading restores player stick and trigger overrides alongside shared axes', async t => {
    const storage = draftStorage();
    const ini = 'Cross = KEY:V\nSDLAxis:righty = RightStickY\nSDLAxis:P4:righty = None\n';
    await t.test('edit only player axes', async sub => {
        const app = await setup(sub, 'draft-player-axes-edit', storage);
        await app.importFile('anyps5-input.ini', ini);
        changeValue(app.get('controller-remap-scope'), 'P2');
        const axes = app.get('axis-remaps').querySelectorAll('select');
        changeValue(axes[3], '-RightStickY');
        changeValue(axes[4], 'R2');
    });
    await t.test('restore the preview and player controls', async sub => {
        const app = await setup(sub, 'draft-player-axes-restore', storage);
        assert.equal(app.get('draft-dialog').open, true);
        app.get('restore-draft').click();
        assert.equal(app.get('preview').value, `${ini}SDLAxis:P2:righty = -RightStickY\nSDLAxis:P2:lefttrigger = R2\n`);
        changeValue(app.get('controller-remap-scope'), 'P2');
        const axes = app.get('axis-remaps').querySelectorAll('select');
        assert.equal(axes[3].value, '-RightStickY');
        assert.equal(axes[4].value, 'R2');
    });
});

test('restoring unfinished edits retains invalid fields and does not enable export', async t => {
    const data = JSON.parse(storedConfiguration('invalid title id'));
    data.entries[0].value = '';
    data.settings[0].value = '-';
    const app = await setup(t, 'draft-invalid-fields', draftStorage(JSON.stringify(data)));
    app.get('restore-draft').click();
    assert.equal(app.get('download').disabled, true);
    assert.equal(app.get('copy').disabled, true);
    assert.equal(app.get('profile-title-id').value, 'invalid title id');
    assert.equal(mouseSensitivity(app).value, '-');
    const binding = app.get('mappings').querySelector('[data-action="Cross"]').querySelectorAll('select')[1];
    assert.equal(binding.value, '');
});

test('copy keeps an unsaved title ID recoverable without marking the copied bindings dirty again', async t => {
    const storage = draftStorage(storedConfiguration());
    const app = await setup(t, 'draft-copy-title', storage);
    app.get('restore-draft').click();
    navigator.clipboard.writeText = async () => {};
    app.get('copy').click();
    await setImmediate();
    const saved = JSON.parse(storage.getItem(draftKey));
    assert.equal(saved.mappingDirty, false);
    assert.equal(saved.titleDirty, true);
    assert.equal(saved.titleId, 'PPSA01234');
    await app.importFile('custom.ini', 'Cross = KEY:J\n');
    assert.equal(app.dialogOpens(), 0);
    assert.equal(JSON.parse(storage.getItem(draftKey)).titleDirty, true);
    assert.equal(JSON.parse(storage.getItem(draftKey)).entries[0].value, 'J');
});

for (const replacement of ['import', 'reset']) {
    test(`cancelled ${replacement} keeps the draft; confirmed ${replacement} clears it`, async t => {
        const raw = storedConfiguration();
        const storage = draftStorage(raw);
        const app = await setup(t, `draft-replacement-${replacement}`, storage);
        app.get('restore-draft').click();
        const replace = async () => {
            if (replacement === 'import') await app.importFile('anyps5-input.ini', 'Cross = KEY:J\n');
            else {
                app.get('reset').click();
                await setImmediate();
            }
        };
        await replace();
        assert.equal(storage.getItem(draftKey), raw);
        app.setDialogDecision('discard');
        await replace();
        assert.equal(storage.getItem(draftKey), null);
        assert.equal(app.get('profile-title-id').value, '');
    });
}

for (const [name, raw] of [
    ['non-JSON', '{'],
    ['unknown version', storedConfiguration().replace('"version":1', '"version":99')],
    ['unknown controller binding', storedConfiguration().replace('"destination":"Circle"', '"destination":"Invalid"')],
    ['trigger destination on a stick axis', storedConfiguration().replace('"destination":"-LeftStickY"', '"destination":"R2"')],
    ['duplicate setting', storedConfiguration().replace('[{"name":"MouseSensitivity","value":"2"}]', '[{"name":"MouseSensitivity","value":"2"},{"name":"MouseSensitivity","value":"3"}]')],
    ['unknown controller slot', storedConfiguration().replace('"button":"a"', '"button":"P5:a"')],
    ['unknown player button', storedConfiguration().replace('"button":"a"', '"button":"P2:unknown"')],
    ['duplicate player button', storedConfiguration().replace('{"button":"a","destination":"Circle"}',
        '{"button":"P2:a","destination":"Cross"},{"button":"P2:a","destination":"Circle"}')],
    ['unknown axis slot', storedConfiguration().replace('"axis":"lefty"', '"axis":"P5:lefty"')],
    ['unknown player axis', storedConfiguration().replace('"axis":"lefty"', '"axis":"P2:unknown"')],
    ['stick destination on a player trigger', storedConfiguration().replace('"axis":"lefty"', '"axis":"P2:lefttrigger"')],
    ['duplicate player axis', storedConfiguration().replace('{"axis":"lefty","destination":"-LeftStickY"}',
        '{"axis":"P2:lefty","destination":"None"},{"axis":"P2:lefty","destination":"-LeftStickY"}')],
    ['oversized', 'x'.repeat(4 * 1024 * 1024 + 1)]
]) {
    test(`ignores the ${name} draft without breaking editing`, async t => {
        const storage = draftStorage(raw);
        const app = await setup(t, `draft-corrupt-${name}`, storage);
        assert.equal(app.get('draft-dialog').open, undefined);
        changeValue(app.get('profile-title-id'), 'PPSA00042', 'input');
        assert.equal(JSON.parse(storage.getItem(draftKey)).titleId, 'PPSA00042');
    });
}

test('blocked storage keeps input edits and the unsaved-changes warning intact', async t => {
    const denied = () => { throw new Error('Storage disabled'); };
    const app = await setup(t, 'draft-storage-disabled', {getItem: denied, setItem: denied, removeItem: denied});
    await app.importFile('anyps5-input.ini', 'Cross = KEY:V\n');
    changeValue(app.get('profile-title-id'), 'PPSA01234', 'input');
    assert.equal(app.get('draft-dialog').open, undefined);
    assert.equal(app.get('preview').value, 'Cross = KEY:V\n');
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
});

test('a draft still saves when storage only has room for the edits', async t => {
    const storage = draftStorage();
    const save = storage.setItem;
    const limit = storedConfiguration().length;
    storage.setItem = (name, value) => {
        if (value.length > limit) throw new DOMException('Storage full', 'QuotaExceededError');
        save(name, value);
    };
    const app = await setup(t, 'draft-limited-room', storage);
    await app.importFile('anyps5-input.ini', 'MouseSensitivity = 2\n');
    changeValue(mouseSensitivity(app), '3', 'input');
    const draft = JSON.parse(storage.getItem(draftKey));
    assert.ok(draft);
    assert.equal(draft.settings[0].value, '3');
    assert.equal(draft.mappingDirty, true);
});

test('a failed storage write leaves the last recoverable version intact', async t => {
    const raw = storedConfiguration();
    const storage = draftStorage(raw);
    storage.setItem = () => { throw new Error('Quota exceeded'); };
    const app = await setup(t, 'draft-storage-quota', storage);
    app.get('restore-draft').click();
    changeValue(app.get('profile-title-id'), 'PPSA00042', 'input');
    assert.equal(app.get('preview-name').textContent, 'anyps5-input.PPSA00042.ini');
    assert.equal(storage.getItem(draftKey), raw);
    assert.equal(window.dispatchEvent(new Event('beforeunload', {cancelable: true})), false);
});
