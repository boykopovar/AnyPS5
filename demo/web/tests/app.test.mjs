import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { setImmediate } from "node:timers/promises";
import { test } from "node:test";
import { locales, translate } from "../i18n.mjs";

const testAsset = (target, expandedBytes) => {
  const sha256 = "a".repeat(64);
  return { size: 3, expandedBytes, sha256, path: `libraries/${target}-${sha256}.zip` };
};
const releaseManifest = (linux = 1024, windows = 1024, tag = "v1-test") => ({ tag,
  platforms: { linux: testAsset("linux", linux), windows: testAsset("windows", windows) } });

class Element {
  children = [];
  dataset = {};
  listeners = new Map();
  value = "";
  checked = false;
  disabled = false;
  textContent = "";

  constructor(hidden = false) { this.hidden = hidden; }
  addEventListener(type, listener) { this.listeners.set(type, listener); }
  setAttribute(name, value) { this[name] = value; }
  removeAttribute(name) { delete this[name]; }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.children = children; }
}

async function setup(t, name, overrides = {}) {
  const html = readFileSync(new URL("../index.html", import.meta.url), "utf8");
  const elements = new Map([...html.matchAll(/<[^>]+\bid="([^"]+)"[^>]*>/gu)].map(match => [
    match[1], new Element(/\shidden(?:\s|>)/u.test(match[0]))
  ]));
  const get = id => {
    assert.ok(elements.has(id), `Missing element: ${id}`);
    return elements.get(id);
  };
  const options = new Map(["disk", "zip", "memory"].map(value => [`[value="${value}"]`, new Element()]));
  get("save").querySelector = selector => options.get(selector);
  if (overrides.folderSelection !== false) get("folder").webkitdirectory = true;
  const workers = [];
  class Worker {
    messages = [];
    terminated = false;
    constructor() { workers.push(this); }
    postMessage(message) { this.messages.push(message); }
    terminate() { this.terminated = true; }
  }
  const globals = {
    document: {
      documentElement: { lang: "", dir: "" },
      activeElement: null,
      getElementById: get,
      createElement: () => new Element(),
      createTextNode: text => ({ textContent: text }),
      querySelector: selector => {
        assert.equal(selector, 'input[name="target"]:checked');
        return { value: "linux" };
      },
      querySelectorAll: () => []
    },
    window: { isSecureContext: true, Worker, WebAssembly, ReadableStream, WritableStream, crypto: { subtle: {} },
      navigator: { locks: { request: (_name, acquire) => acquire() } }, ...overrides },
    Worker,
    localStorage: overrides.storage ?? { getItem: () => null, setItem: () => {} },
    fetch: overrides.fetch ?? (async () => ({
      ok: true,
      json: async () => releaseManifest()
    }))
  };
  for (const [key, value] of Object.entries(globals)) {
    const original = Object.getOwnPropertyDescriptor(globalThis, key);
    Object.defineProperty(globalThis, key, { value, configurable: true, writable: true });
    t.after(() => {
      if (original) Object.defineProperty(globalThis, key, original);
      else delete globalThis[key];
    });
  }
  await import(new URL(`../app.mjs?${name}`, import.meta.url));
  await setImmediate();
  return { get, workers };
}

function selectLanguage(get, code) {
  const selector = get("locale");
  selector.value = code;
  selector.onchange();
}

test("the language selector restores the preference and opens any language directly", async t => {
  const storage = new Map([["anyps5.converter.locale", "pt-BR"]]);
  const { get } = await setup(t, "locale-select", {
    storage: { getItem: key => storage.get(key), setItem: (key, value) => storage.set(key, value) }
  });
  const selector = get("locale");
  assert.equal(selector.hidden, false);
  assert.equal(selector.value, "pt-BR");
  assert.equal(document.documentElement.lang, "pt-BR");
  assert.deepEqual(selector.children.map(option => ({
    code: option.value, name: option.textContent, lang: option.lang, direction: option.dir
  })), locales.map(entry => ({ ...entry, lang: entry.code })));

  selectLanguage(get, "ar");
  assert.equal(document.documentElement.lang, "ar");
  assert.equal(document.documentElement.dir, "rtl");
  selectLanguage(get, "es");
  assert.equal(document.documentElement.lang, "es");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(storage.get("anyps5.converter.locale"), "es");
});

async function inspect(worker, count, warnings = [{ key: "warnModulesMissing" }]) {
  for (let index = 0; index < count; index++) {
    await worker.onmessage({ data: {
      type: "inspected", index,
      summary: { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024, windowsSelectedBytes: 1024, warnings }
    } });
  }
  await worker.onmessage({ data: { type: "inspection-complete" } });
  await setImmediate();
}

test("mixed file drops name only unsupported files and retain selection context", async t => {
  const { get, workers } = await setup(t, "mixed-file-drop-diagnostics");
  const files = ["game.ZIP", "notes.txt", "cover.png"].map(name => new File(["input"], name));
  get("drop").classList = { remove() {} };
  get("drop").ondrop({ preventDefault() {}, dataTransfer: { files } });
  await setImmediate();

  assert.equal(workers.length, 0);
  assert.equal(get("error").children[0].textContent,
    translate("en", "unsupportedBatchInputs", { names: "notes.txt, cover.png" }));
  const report = get("error").children[1].children[1].textContent;
  assert.match(report, /game\.ZIP, notes\.txt, cover\.png/u);

  get("file").files = [new File(["zip"], "valid.zip"), new File(["zip"], "other.ZIP")];
  get("file").onchange();
  await setImmediate();
  assert.equal(workers.length, 1);
  assert.deepEqual(workers[0].messages.map(message => message.type), ["inspect"]);
  assert.equal(get("error").hidden, true);
});

test("collapsed advanced options identify a selected patch until input changes", async t => {
  const { get, workers } = await setup(t, "advanced-patch");
  await selected(get, workers, "app.zip");
  get("advanced").onclick();
  assert.equal(get("advanced").ariaExpanded, "true");
  get("patch").files = [new File(["format = 1"], "local.toml")];
  await get("patch").onchange();
  get("advanced").onclick();
  assert.equal(get("advanced").ariaExpanded, "false");
  assert.equal(get("patch-active").hidden, false);
  assert.equal(get("patch-active").textContent, "local.toml");
  get("change").onclick();
  assert.equal(get("patch-active").hidden, true);
  assert.equal(get("patch-active").textContent, "");
});

test("the unavailable folder picker explains the alternative in the active language", async t => {
  const { get } = await setup(t, "folder-picker-language", { folderSelection: false });
  assert.equal(get("choose-folder").disabled, true);
  assert.equal(get("choose-folder").title, translate("en", "folderUnsupported"));
  assert.equal(get("folder-fallback").hidden, false);
  assert.equal(get("folder-fallback").textContent, translate("en", "folderUnsupported"));
  assert.equal(get("choose")["aria-describedby"], "folder-fallback");

  selectLanguage(get, "de");

  assert.equal(get("choose-folder").disabled, true);
  assert.equal(get("choose-folder").title, translate("de", "folderUnsupported"));
  assert.equal(get("folder-fallback").textContent, translate("de", "folderUnsupported"));
});

test("the ZIP chooser has no folder fallback description when folder selection works", async t => {
  const { get } = await setup(t, "folder-picker-supported");
  assert.equal(get("choose-folder").disabled, false);
  assert.equal(get("folder-fallback").hidden, true);
  assert.equal(get("choose")["aria-describedby"], undefined);
});

test("the visible inspection progress follows language changes", async t => {
  const { get, workers } = await setup(t, "locale-progress-visible");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  await workers[0].onmessage({ data: { type: "progress", phase: translate("en", "inspectingFiles"), phaseKey: "inspectingFiles", completed: 1, total: 2, appName: "app.zip" } });
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "inspectingFiles"));
  assert.equal(get("percent").textContent, "50%");
});

test("unchanged progress phases are written once and still follow language changes", async t => {
  const { get, workers } = await setup(t, "progress-phase-write-count");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  const phase = get("phase");
  let phaseText = phase.textContent;
  let writes = 0;
  Object.defineProperty(phase, "textContent", {
    configurable: true,
    get: () => phaseText,
    set: value => { writes++; phaseText = value; }
  });
  phaseText = "";
  for (const completed of [10, 20, 30]) {
    await workers[0].onmessage({ data: {
      type: "progress", phaseKey: "inspectingFiles", completed, total: 100, appName: "app.zip"
    } });
  }
  assert.equal(writes, 1);
  assert.equal(get("progress").value, 30);
  assert.equal(get("percent").textContent, "30%");

  selectLanguage(get, "de");
  assert.equal(writes, 2);
  assert.equal(phase.textContent, translate("de", "inspectingFiles"));
});

test("later worker progress uses the active language", async t => {
  const { get, workers } = await setup(t, "locale-progress-future");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  selectLanguage(get, "de");
  await workers[0].onmessage({ data: { type: "progress", phase: translate("en", "inspectingFiles"), phaseKey: "inspectingFiles", completed: 1, total: 2, appName: "app.zip" } });
  assert.equal(get("phase").textContent, translate("de", "inspectingFiles"));
});

test("progress labels translate for batches and native stages while log messages remain unchanged", async t => {
  const { get, workers } = await setup(t, "locale-progress-batch");
  get("file").files = [{ name: "first.zip" }, { name: "second.zip" }];
  get("file").onchange();
  const worker = workers[0];
  await worker.onmessage({ data: { type: "progress", stage: 0, appCount: 2, appIndex: 1, appName: "second.zip" } });
  await worker.onmessage({ data: { type: "progress", message: "native log", appName: "second.zip" } });
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "appProgress", { index: 2, count: 2, phase: translate("de", "stage0") }));
  assert.equal(get("log").textContent, "second.zip: native log");
});

for (const focused of ["cancel", "theme"]) {
  test("inspection completion handles focus from " + focused, async t => {
    const { get, workers } = await setup(t, "inspection-focus-" + focused);
    get("file").files = [{ name: "app.zip" }];
    get("file").onchange();
    assert.equal(get("cancel").hidden, false);
    document.activeElement = get(focused);
    get("change").focus = () => {
      assert.equal(get("selection").hidden, false);
      assert.equal(get("change").disabled, false);
      document.activeElement = get("change");
    };
    await inspect(workers[0], 1);
    assert.equal(get("cancel").hidden, true);
    assert.equal(document.activeElement, get(focused === "cancel" ? "change" : "theme"));
  });
}

test("changing language translates the initial inspection phase", async t => {
  const { get } = await setup(t, "locale-progress-start");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "inspectingFiles"));
});

test("changing language translates the initial batch label", async t => {
  const { get } = await setup(t, "locale-progress-start-batch");
  get("file").files = [{ name: "a.zip" }, { name: "b.zip" }];
  get("file").onchange();
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "inspectingFiles"));
  assert.equal(get("current-file").textContent, translate("de", "inspectingBatch", { count: 2 }));
});

test("changing language translates folder cleanup without disturbing it", async t => {
  const pending = deferred();
  let removed = 0;
  const directory = {};
  const parent = {
    async getDirectoryHandle(name, options) {
      if (!options?.create) throw Object.assign(new Error("missing"), { name: "NotFoundError" });
      return directory;
    },
    async removeEntry() { removed++; await pending.promise; }
  };
  const { get, workers } = await setup(t, "locale-cleanup", { showDirectoryPicker: async () => parent });
  const currentWorker = await selected(get, workers, "app.zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();
  await get("convert").onclick();
  await currentWorker.onmessage({ data: { type: "progress", phaseKey: "phaseCompressingZip", completed: 3, total: 4, input: "previous file" } });
  assert.equal(get("current-file").textContent, "previous file");
  assert.equal(get("percent").textContent, "75%");
  const cancelling = get("cancel").onclick();
  await setImmediate();
  assert.equal(removed, 1);
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "removingOutputFolder"));
  assert.equal(get("current-file").textContent, "");
  assert.equal(get("percent").textContent, "");
  assert.equal(get("progress").value, undefined);
  await currentWorker.onmessage({ data: { type: "progress", phase: translate("en", "phaseCompressingZip"), phaseKey: "phaseCompressingZip", completed: 1, total: 2, input: "stale" } });
  assert.equal(get("phase").textContent, translate("de", "removingOutputFolder"));
  assert.notEqual(get("current-file").textContent, "stale");
  assert.equal(get("status").hidden, false);
  assert.equal(removed, 1);
  pending.resolve();
  await cancelling;
  assert.equal(removed, 1);
  assert.equal(get("status").hidden, true);
});

for (const stage of ["constructor", "postMessage"]) {
  test(`A worker ${stage} failure restores selection and permits retry`, async t => {
    const { get, workers } = await setup(t, `startup-${stage}`);
    const OriginalWorker = globalThis.Worker;
    const message = stage === "constructor" ? "Worker creation denied" : "Input could not be cloned";
    globalThis.Worker = class extends OriginalWorker {
      constructor() {
        if (stage === "constructor") throw new DOMException(message, "SecurityError");
        super();
      }
      postMessage() { throw new DOMException(message, "DataCloneError"); }
    };
    get("file").files = [{ name: "first.zip" }];
    get("file").onchange();
    await setImmediate();
    globalThis.Worker = OriginalWorker;

    assert.equal(get("error").hidden, false);
    assert.equal(get("error").children[0].textContent, message);
    assert.equal(get("status").hidden, true);
    assert.equal(get("cancel").hidden, true);
    assert.equal(get("drop").hidden, false);
    for (const id of ["choose", "choose-folder", "change", "target", "save", "intel"]) {
      assert.equal(get(id).disabled, false, id);
    }
    assert.equal(get("convert").disabled, true);
    assert.equal(workers.length, stage === "constructor" ? 0 : 1);
    for (const worker of workers) assert.equal(worker.terminated, true);

    get("file").files = [{ name: "replacement.zip" }];
    get("file").onchange();
    const replacement = workers.at(-1);
    assert.deepEqual(replacement.messages[0].inputs.map(input => input.name), ["replacement.zip"]);
    await inspect(replacement, 1);
    assert.equal(get("error").hidden, true);
    assert.equal(get("archive-name").textContent, "replacement.zip");
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    assert.equal(get("convert").disabled, false);
  });
}

for (const kind of ["zip", "batch", "folder"]) {
  test(`Change resets an inspected ${kind} and permits a new conversion`, async t => {
    const { get, workers } = await setup(t, kind);
    assert.equal(get("convert").disabled, true);
    if (kind === "folder") {
      get("folder").files = [{ name: "eboot.bin", webkitRelativePath: "app/eboot.bin" }];
      get("folder").value = "app";
      get("folder").onchange();
      assert.equal(get("folder").value, "");
      assert.equal(workers[0].messages[0].inputs[0].files[0].path, "app/eboot.bin");
    } else {
      get("file").files = kind === "batch" ? [{ name: "first.zip" }, { name: "second.zip" }] : [{ name: "first.zip" }];
      get("file").onchange();
    }
    const first = workers[0];
    assert.equal(first.messages[0].type, "inspect");
    assert.equal(first.messages[0].inputs.length, kind === "batch" ? 2 : 1);
    get("change").onclick();
    assert.equal(first.terminated, false);
    await inspect(first, first.messages[0].inputs.length);
    assert.equal(get("selection").hidden, false);
    assert.equal(get("drop").hidden, true);
    assert.equal(get("warnings").hidden, false);
    assert.equal(get("app-list").children.length, first.messages[0].inputs.length);
    assert.equal(get("app-list").hidden, kind !== "batch");
    assert.equal(get("patch-options").hidden, kind === "batch");
    assert.equal(get("remove-patch").hidden, true);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    assert.equal(get("convert").disabled, false);

    get("change").onclick();
    assert.equal(first.terminated, true);
    assert.equal(get("file").value, "");
    assert.equal(get("folder").value, "");
    assert.equal(get("patch").value, "");
    assert.equal(get("patch-options").hidden, true);
    assert.equal(get("selection").hidden, true);
    assert.equal(get("warnings").hidden, true);
    assert.equal(get("app-list").hidden, true);
    assert.equal(get("app-list").children.length, 0);
    assert.equal(get("drop").hidden, false);
    assert.equal(get("acknowledge").checked, false);
    assert.equal(get("convert").disabled, true);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    assert.equal(get("convert").disabled, true);
    get("change").onclick();

    get("file").files = [{ name: "replacement.zip" }];
    get("file").onchange();
    assert.equal(workers.length, 2);
    const replacement = workers[1];
    assert.deepEqual(replacement.messages[0].inputs.map(input => input.name), ["replacement.zip"]);
    assert.equal(get("convert").disabled, true);
    await inspect(replacement, 1);
    assert.equal(get("archive-name").textContent, "replacement.zip");
    assert.equal(get("app-list").children.length, 1);
    assert.equal(get("app-list").hidden, true);
    assert.equal(get("convert").disabled, true);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    assert.equal(get("convert").disabled, false);
    const patch = new File(["format = 1"], "patch.toml");
    get("patch").files = [patch];
    await get("patch").onchange();
    await get("convert").onclick();
    assert.equal(replacement.messages.at(-1).type, "convert");
    assert.equal(await replacement.messages.at(-1).patchFile.text(), await patch.text());
    assert.equal(replacement.terminated, false);
  });
}

function patchPicker(get) {
  const picker = get("patch");
  Object.defineProperty(picker, "value", { set(value) {
    assert.equal(value, "");
    picker.files = [];
  } });
  picker.focus = () => { document.activeElement = picker; };
  return picker;
}

for (const kind of ["pending", "oversized", "invalid", "valid"]) {
  test("removing a " + kind + " patch keeps the inspected app", async t => {
    const { get, workers } = await setup(t, "remove-" + kind);
    const picker = patchPicker(get);
    const remove = get("remove-patch");
    const worker = await selected(get, workers, "app.zip");
    assert.equal(remove.hidden, true);
    const read = deferred();
    const file = new File([kind === "invalid" ? new Uint8Array([255]) : kind === "oversized" ? " ".repeat(1048577) : "format = 1"], "patch.toml");
    if (kind === "pending") file.arrayBuffer = () => read.promise;
    picker.files = [file];
    const pending = picker.onchange();
    if (kind !== "pending") await pending;
    if (kind === "oversized" || kind === "invalid") {
      await get("convert").onclick();
      assert.equal(get("error").hidden, false);
    }
    assert.equal(remove.hidden, false);
    assert.equal(remove.disabled, false);
    document.activeElement = remove;
    remove.onclick();
    assert.equal(document.activeElement, picker);
    assert.equal(remove.hidden, true);
    assert.equal(get("error").hidden, true);
    assert.equal(get("acknowledge").checked, true);
    assert.equal(get("convert").disabled, false);
    read.resolve(new ArrayBuffer(1));
    await pending;
    assert.equal(remove.hidden, true);
    await get("convert").onclick();
    assert.deepEqual(worker.messages.map(message => message.type), ["inspect", "convert"]);
    assert.equal(worker.messages.at(-1).patchFile, undefined);
  });
}

test("removal preserves output errors and allows another patch", async t => {
  let attempts = 0;
  const { get, workers } = await setup(t, "remove-output-error", {
    showSaveFilePicker: async () => {
      if (!attempts++) throw new DOMException("denied", "NotAllowedError");
      return { createWritable: async () => ({}) };
    }
  });
  const picker = patchPicker(get);
  const worker = await selected(get, workers, "app.zip");
  picker.files = [new File(["first"], "a.toml")];
  await picker.onchange();
  await get("convert").onclick();
  document.activeElement = get("theme");
  get("remove-patch").onclick();
  assert.equal(document.activeElement, get("theme"));
  assert.equal(get("error").hidden, false);
  picker.files = [new File(["second"], "b.toml")];
  await picker.onchange();
  await get("convert").onclick();
  assert.equal(get("remove-patch").disabled, true);
  assert.equal(await worker.messages.at(-1).patchFile.text(), "second");
  await get("cancel").onclick();
  assert.equal(get("remove-patch").hidden, true);
  assert.deepEqual(picker.files, []);
});

test("the readiness note tracks the current pending patch read", async t => {
  const { get, workers } = await setup(t, "pending-patch-note");
  const picker = patchPicker(get);
  await selected(get, workers, "app.zip");

  const firstRead = deferred();
  const first = new File(["first"], "first.toml");
  first.arrayBuffer = () => firstRead.promise;
  picker.files = [first];
  const pendingFirst = picker.onchange();
  assert.equal(get("ready-note").textContent, translate("en", "readyReadingPatch", { name: first.name }));
  assert.equal(get("convert").disabled, true);

  picker.files = [];
  picker.onchange();
  assert.match(get("ready-note").textContent, /Libraries:/u);
  assert.equal(get("convert").disabled, false);

  const secondRead = deferred();
  const second = new File(["second"], "second.toml");
  second.arrayBuffer = () => secondRead.promise;
  picker.files = [second];
  const pendingSecond = picker.onchange();
  assert.equal(get("ready-note").textContent, translate("en", "readyReadingPatch", { name: second.name }));
  assert.equal(get("convert").disabled, true);

  firstRead.resolve(new TextEncoder().encode("first").buffer);
  await pendingFirst;
  assert.equal(get("ready-note").textContent, translate("en", "readyReadingPatch", { name: second.name }));
  assert.equal(get("convert").disabled, true);

  secondRead.resolve(new TextEncoder().encode("second").buffer);
  await pendingSecond;
  assert.match(get("ready-note").textContent, /Libraries:/u);
  assert.equal(get("convert").disabled, false);
});

test("an oversized game patch is rejected before opening the ZIP destination", async t => {
  let pickers = 0;
  const { get, workers } = await setup(t, "oversized-patch", {
    showSaveFilePicker: async () => {
      pickers++;
      return { createWritable: async () => ({}) };
    }
  });
  const worker = await selected(get, workers, "app.zip");
  const limit = 1024 * 1024;
  get("patch").files = [new File([" ".repeat(limit + 1)], "large.toml")];
  await get("patch").onchange();
  await get("convert").onclick();
  assert.equal(pickers, 0);
  assert.equal(get("error").hidden, false);
  assert.equal(get("error").children[0].textContent, translate("en", "patchTooLarge"));
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
  assert.equal(worker.terminated, false);
  assert.deepEqual(worker.messages.map(message => message.type), ["inspect"]);

  const patch = new File([" ".repeat(limit)], "patch.toml");
  get("patch").files = [patch];
  await get("patch").onchange();
  await get("convert").onclick();
  assert.equal(pickers, 1);
  assert.equal(get("error").hidden, true);
  assert.deepEqual(worker.messages.map(message => message.type), ["inspect", "convert"]);
  assert.equal(await worker.messages.at(-1).patchFile.text(), await patch.text());
});

test("a patch with invalid UTF-8 keeps the input ready for a replacement", async t => {
  let pickers = 0;
  const { get, workers } = await setup(t, "invalid-utf8-patch", {
    showSaveFilePicker: async () => {
      pickers++;
      return { createWritable: async () => ({}) };
    }
  });
  const worker = await selected(get, workers, "app.zip");
  get("patch").files = [new File([new Uint8Array([0xff, 0xfe, 0x61, 0])], "utf16.toml")];
  await get("patch").onchange?.();
  await get("convert").onclick();
  assert.equal(pickers, 0);
  assert.equal(get("error").children[0].textContent, translate("en", "patchReadError"));
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);

  const replacement = new File(["format = 1"], "utf8.toml");
  const readBytes = replacement.arrayBuffer.bind(replacement);
  let reads = 0;
  replacement.arrayBuffer = () => {
    reads++;
    return readBytes();
  };
  get("patch").files = [replacement];
  const read = get("patch").onchange();
  assert.equal(get("convert").disabled, true);
  await read;
  await get("convert").onclick();
  assert.equal(pickers, 1);
  assert.deepEqual(worker.messages.map(message => message.type), ["inspect", "convert"]);
  assert.equal(await worker.messages.at(-1).patchFile.text(), "format = 1");
  assert.equal(reads, 1);
});

function deferred() {
  let resolve;
  let reject;
  const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
  return { promise, resolve, reject };
}

async function selected(get, workers, name) {
  get("file").files = [{ name }];
  get("file").onchange();
  const current = workers.at(-1);
  await inspect(current, 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  return current;
}

const validReleaseResponse = () => ({ ok: true, json: async () => releaseManifest() });

test("the download estimate follows the inspected batch and platform", async t => {
  const { get, workers } = await setup(t, "download-estimate", {
    showSaveFilePicker: async () => ({}),
    fetch: async () => ({ ok: true, json: async () => ({
      ...releaseManifest(0, 150 * 1024 * 1024)
    }) })
  });
  const note = get("save-note");
  assert.doesNotMatch(note.textContent, /Estimated/u);
  get("file").files = [{ name: "a.zip" }, { name: "b.zip" }];
  get("file").onchange();
  await inspect(workers[0], 2, []);
  assert.match(note.textContent, /16.0 MiB/u);
  document.querySelector = () => ({ value: "windows" });
  get("target").listeners.get("change")();
  assert.match(note.textContent, /316.0 MiB/u);
  assert.ok(note.textContent.includes(translate("en", "directRecommended")));
  assert.equal(get("convert").disabled, false);
  selectLanguage(get, "de");
  assert.ok(note.textContent.includes(translate("de", "directRecommended")));
  get("change").onclick();
  assert.doesNotMatch(note.textContent, /316.0/u);
});

test("Memory downloads reflect the target budget before inspection", async t => {
  const { get, workers } = await setup(t, "memory-budget-before-inspection", {
    fetch: async () => ({
      ok: true,
      json: async () => ({
        ...releaseManifest(248 * 1024 * 1024 + 1, 248 * 1024 * 1024)
      })
    })
  });
  const memory = get("save").querySelector('[value="memory"]');
  assert.equal(workers.length, 0);
  assert.equal(memory.disabled, true);
  assert.equal(get("browser-note").hidden, false);
  assert.match(get("browser-note").textContent, /exceeds the memory-download limit/);

  globalThis.document.querySelector = () => ({ value: "windows" });
  get("target").listeners.get("change")();
  assert.equal(memory.disabled, false);

  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  assert.equal(memory.disabled, true);
});

test("selecting an input refreshes a previously loaded release and its memory budget", async t => {
  const pending = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "refresh-loaded-release", { fetch: () => {
    calls++;
    return calls === 1 ? Promise.resolve({ ok: true, json: async () => releaseManifest(250 * 1024 * 1024, 1024, "v1-previous") }) : pending.promise;
  } });
  const memory = get("save").querySelector('[value="memory"]');
  assert.equal(memory.disabled, true);
  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  assert.equal(calls, 2);
  assert.equal(get("convert").disabled, true);
  pending.resolve(validReleaseResponse());
  await setImmediate();
  assert.equal(memory.disabled, false);
  assert.equal(get("convert").disabled, false);
  assert.match(get("ready-note").textContent, /v1-test/);
});

test("selecting an input retries release information after a transient failure", async t => {
  let calls = 0;
  const { get, workers } = await setup(t, "retry-release-info", { fetch: async () => {
    calls++;
    if (calls === 1) throw new TypeError("temporary network failure");
    return validReleaseResponse();
  } });
  assert.equal(get("error").hidden, false);
  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();
  assert.equal(calls, 2);
  assert.equal(get("error").hidden, true);
  assert.equal(get("convert").disabled, false);
  assert.match(get("ready-note").textContent, /v1-test/);
});

test("selecting an input does not duplicate an in-flight release request", async t => {
  const pending = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "release-in-flight", { fetch: () => { calls++; return pending.promise; } });
  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  assert.equal(calls, 1);
  assert.equal(get("convert").disabled, true);
  pending.resolve(validReleaseResponse());
  await setImmediate();
  assert.equal(get("convert").disabled, false);
});

test("malformed release JSON stays localized and can be retried after inspection", async t => {
  let calls = 0;
  const { get, workers } = await setup(t, "malformed-release-json", { fetch: async () => {
    calls++;
    return calls === 2
      ? { ok: true, json: async () => { throw new SyntaxError("Unexpected end of JSON input"); } }
      : validReleaseResponse();
  } });
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  const worker = workers[0];
  await inspect(worker, 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();

  assert.equal(calls, 2);
  assert.equal(workers.length, 1);
  assert.equal(get("release-failure").hidden, false);
  assert.equal(get("release-message").textContent, translate("en", "invalidReleaseInfo"));
  assert.equal(get("convert").disabled, true);
  selectLanguage(get, "de");
  assert.equal(get("release-message").textContent, translate("de", "invalidReleaseInfo"));

  get("retry-release").onclick();
  await setImmediate();
  assert.equal(calls, 3);
  assert.equal(workers.length, 1);
  assert.equal(get("release-failure").hidden, true);
  assert.equal(get("convert").disabled, false);
  assert.equal(worker.messages.filter(message => message.type === "inspect").length, 1);
});

test("release information retry can fail again and later recover", async t => {
  let calls = 0;
  const { get, workers } = await setup(t, "release-repeat-failure", { fetch: async () => {
    calls++;
    if (calls < 3) throw new TypeError("temporary network failure");
    return validReleaseResponse();
  } });
  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  await setImmediate();
  assert.equal(calls, 2);
  assert.equal(workers[0].terminated, false);
  await inspect(workers[0], 1);
  assert.equal(get("release-failure").hidden, false);
  assert.equal(get("convert").disabled, true);
  get("retry-release").onclick();
  get("retry-release").onclick();
  assert.equal(workers.length, 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();
  assert.equal(calls, 3);
  assert.equal(get("error").hidden, true);
  assert.equal(get("convert").disabled, false);
});


test("a failed release refresh preserves inspection and invalidates its retry on change", async t => {
  const refresh = deferred();
  const retry = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "release-retry-change", {
    fetch: async () => [validReleaseResponse(), refresh.promise, retry.promise, validReleaseResponse()][calls++]
  });
  const first = await selected(get, workers, "first.zip");
  refresh.resolve({ ok: false, status: 503 });
  await setImmediate();
  assert.equal(first.terminated, false);
  assert.equal(get("acknowledge").checked, true);
  assert.equal(get("convert").disabled, true);
  assert.match(get("release-message").textContent, /503/u);
  selectLanguage(get, "de");
  assert.match(get("release-message").textContent, /Release-Informationen/u);
  get("retry-release").onclick();
  get("change").onclick();
  await selected(get, workers, "new.zip");
  retry.reject(new TypeError("old failure"));
  await setImmediate();
  assert.equal(get("release-failure").hidden, true);
  assert.equal(get("convert").disabled, false);
  assert.equal(workers[1].terminated, false);
});

test("a rejected release request cannot replace cancellation or terminate a newer inspection", async t => {
  const pending = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "stale-release-rejection", { fetch: async () => {
    calls++;
    if (calls === 1) throw new TypeError("initial failure");
    if (calls === 2) return pending.promise;
    return validReleaseResponse();
  } });
  get("file").files = [{ name: "old.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  get("cancel").onclick();
  await setImmediate();
  const cancelled = get("error").children[0].textContent;
  pending.reject(new TypeError("stale failure"));
  await setImmediate();
  assert.equal(get("error").children[0].textContent, cancelled);
  get("file").files = [{ name: "new.zip" }];
  get("file").onchange();
  await inspect(workers[1], 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();
  assert.equal(calls, 3);
  assert.equal(workers[1].terminated, false);
  assert.equal(get("error").hidden, true);
  assert.equal(get("convert").disabled, false);
});

test("a late rejected release request does not affect an active replacement worker", async t => {
  const old = deferred();
  const replacement = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "stale-release-after-replacement", { fetch: async () => {
    calls++;
    if (calls === 1) throw new TypeError("initial failure");
    return calls === 2 ? old.promise : replacement.promise;
  } });
  get("file").files = [{ name: "old.zip" }];
  get("file").onchange();
  assert.equal(get("cancel").hidden, false);
  await get("cancel").onclick();
  assert.equal(workers[0].terminated, true);
  get("file").files = [{ name: "new.zip" }];
  get("file").onchange();
  const current = workers[1];
  old.reject(new TypeError("stale failure"));
  await setImmediate();
  assert.equal(current.terminated, false);
  assert.equal(get("error").hidden, true);
  await inspect(current, 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  replacement.resolve(validReleaseResponse());
  await setImmediate();
  assert.equal(calls, 3);
  assert.equal(get("convert").disabled, false);
});

test("a late successful release request cannot hide a replacement request failure", async t => {
  const old = deferred();
  const replacement = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "stale-release-success", { fetch: async () => {
    calls++;
    if (calls === 1) throw new TypeError("initial failure");
    return calls === 2 ? old.promise : replacement.promise;
  } });
  get("file").files = [{ name: "old.zip" }];
  get("file").onchange();
  assert.equal(get("cancel").hidden, false);
  await get("cancel").onclick();
  assert.equal(workers[0].terminated, true);
  get("file").files = [{ name: "new.zip" }];
  get("file").onchange();
  replacement.reject(new TypeError("replacement failure"));
  await setImmediate();
  await inspect(workers[1], 1);
  assert.equal(get("release-failure").hidden, false);
  assert.equal(workers[1].terminated, false);
  old.resolve(validReleaseResponse());
  await setImmediate();
  assert.equal(get("release-failure").hidden, false);
  assert.equal(get("convert").disabled, true);
});


for (const [name, bad] of [
  ["HTTP error", { ok: false, status: 503 }],
  ["invalid manifest", { ok: true, json: async () => ({ tag: "bad" }) }],
  ["negative Linux library size", { ok: true, json: async () => ({
    tag: "v1-test", platforms: { linux: { expandedBytes: -1 }, windows: { expandedBytes: 1024 } }
  }) }],
  ["oversized Windows library size", { ok: true, json: async () => ({
    tag: "v1-test", platforms: { linux: { expandedBytes: 1024 }, windows: { expandedBytes: 512 * 1024 * 1024 + 1 } }
  }) }]
]) {
  test(`selecting an input retries release information after ${name}`, async t => {
    let calls = 0;
    const { get, workers } = await setup(t, `retry-${name}`, { fetch: async () => ++calls === 1 ? bad : validReleaseResponse() });
    assert.equal(get("error").hidden, false);
    get("file").files = [{ name: "retry.zip" }];
    get("file").onchange();
    await inspect(workers[0], 1);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    await setImmediate();
    assert.equal(calls, 2);
    assert.equal(get("error").hidden, true);
    assert.equal(get("convert").disabled, false);
  });
}

test("invalid target asset metadata blocks only that target and can be retried", async t => {
  let releaseCalls = 0;
  let pickerCalls = 0;
  const invalidRelease = releaseManifest();
  invalidRelease.platforms.windows.sha256 = "bad-digest";
  const { get, workers } = await setup(t, "invalid-target-asset", {
    showSaveFilePicker: async () => { pickerCalls++; return {}; },
    fetch: async () => ++releaseCalls <= 2
      ? { ok: true, json: async () => invalidRelease }
      : validReleaseResponse()
  });
  let target = "windows";
  document.querySelector = () => ({ value: target });
  const setTarget = value => {
    target = value;
    get("target").listeners.get("change")();
  };
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1, []);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();

  assert.equal(releaseCalls, 2);
  assert.equal(get("release-failure").hidden, false);
  assert.equal(get("release-message").textContent, translate("en", "invalidReleaseInfo"));
  assert.equal(get("convert").disabled, true);
  assert.equal(pickerCalls, 0);

  setTarget("linux");
  assert.equal(get("release-failure").hidden, true);
  assert.equal(get("convert").disabled, false);
  setTarget("windows");
  assert.equal(get("convert").disabled, true);
  await get("retry-release").onclick();
  await setImmediate();
  assert.equal(releaseCalls, 3);
  assert.equal(get("release-failure").hidden, true);
  assert.equal(get("convert").disabled, false);
  assert.equal(pickerCalls, 0);
});

for (const focused of ["cancel", "locale"]) {
  test("memory ZIP completion handles focus from " + focused, async t => {
    const { get, workers } = await setup(t, "complete-focus-" + focused);
    const worker = await selected(get, workers, "first.zip");
    await get("convert").onclick();
    assert.equal(get("cancel").hidden, false);
    document.activeElement = get(focused);
    get("download").focus = () => {
      assert.equal(get("done").hidden, false);
      assert.equal(get("download").hidden, false);
      assert.match(get("download").href, /^blob:/u);
      document.activeElement = get("download");
    };
    await worker.onmessage({ data: {
      type: "complete", mode: "memory", blob: new Blob(["zip"]), outputName: "program.elf", size: 3, release: "v1-test", apps: 1
    } });
    assert.equal(get("cancel").hidden, true);
    assert.equal(document.activeElement, get(focused === "cancel" ? "download" : "locale"));
    assert.match(get("result-announcement").textContent, /Conversion complete/u);
    get("change").onclick();
    assert.equal(get("result-announcement").textContent, "");
  });
}

for (const [mode, moveFocus] of [["disk", false], ["zip", false], ["zip", true]]) {
  test(`completed ${mode} output ${moveFocus ? "preserves later focus" : "focuses the result"}`, async t => {
    const pending = deferred();
    const { get, workers } = await setup(t, `direct-completion-${mode}-${moveFocus}`, {
      showSaveFilePicker: async () => ({ createWritable: async () => ({ close: () => pending.promise }) }),
      showDirectoryPicker: async () => ({
        async getDirectoryHandle(_name, options) {
          if (!options?.create) throw new DOMException("Missing", "NotFoundError");
          return {};
        }
      })
    });
    const worker = await selected(get, workers, "app.zip");
    get("save").value = mode;
    get("save").listeners.get("change")();
    await get("convert").onclick();
    assert.equal(get("cancel").hidden, false);
    document.activeElement = get("cancel");
    document.body = {};
    get("completion").focus = () => {
      assert.equal(get("done").hidden, false);
      assert.equal(get("download").hidden, true);
      document.activeElement = get("completion");
    };
    const complete = worker.onmessage({ data: {
      type: "complete", mode, outputName: "app.elf", size: 1, apps: 1, release: "v1-test"
    } });
    if (mode === "zip") {
      assert.equal(get("cancel").hidden, true);
      document.activeElement = moveFocus ? get("locale") : document.body;
      pending.resolve();
    }
    await complete;
    assert.equal(get("done").hidden, false);
    assert.equal(document.activeElement, get(moveFocus ? "locale" : "completion"));
  });
}

test("ZIP completion reports the chosen basename and retains it after a language change", async t => {
  let suggestedName;
  const { get, workers } = await setup(t, "chosen-zip-basename", {
    showSaveFilePicker: async options => {
      suggestedName = options.suggestedName;
      return { name: "revised.zip", async createWritable() { return { async close() {} }; } };
    }
  });
  const worker = await selected(get, workers, "first.zip");
  await get("convert").onclick();
  assert.equal(suggestedName, "first-linux.zip");
  await worker.onmessage({ data: {
    type: "complete", mode: "zip", outputName: "main.elf", size: 12, release: "v1-test", apps: 1
  } });

  assert.match(get("result-info").textContent, /main\.elf/u);
  assert.match(get("result-info").textContent, /revised\.zip/u);
  assert.match(get("result-announcement").textContent, /revised\.zip/u);
  selectLanguage(get, "de");
  assert.match(get("result-info").textContent, /main\.elf/u);
  assert.match(get("result-info").textContent, /revised\.zip/u);
});

test("a failed ZIP close never announces the picker-chosen name as saved", async t => {
  const { get, workers } = await setup(t, "failed-chosen-zip-close", {
    showSaveFilePicker: async () => ({
      name: "revised.zip", async createWritable() { return { async close() { throw new Error("commit denied"); }, async abort() {} }; }
    })
  });
  const worker = await selected(get, workers, "first.zip");
  await get("convert").onclick();
  await worker.onmessage({ data: {
    type: "complete", mode: "zip", outputName: "main.elf", size: 12, release: "v1-test", apps: 1
  } });
  assert.equal(get("done").hidden, true);
  assert.equal(get("error").children[0].textContent,
    translate("en", "cannotWriteFile", { name: "revised.zip", message: "commit denied" }));
  assert.doesNotMatch(get("error").children[0].textContent, /saved as/u);
});

test("changing the input returns keyboard focus to the ZIP picker", async t => {
  const { get, workers } = await setup(t, "change-focus");
  await selected(get, workers, "first.zip");
  document.activeElement = get("change");
  get("choose").focus = () => {
    assert.equal(get("drop").hidden, false);
    assert.equal(get("choose").disabled, false);
    document.activeElement = get("choose");
  };
  get("change").onclick();
  assert.equal(document.activeElement, get("choose"));
});

for (const outcome of ["error", "handle", "writable", "directory"]) {
  test(`a cancelled ${outcome} callback cannot change the replacement worker`, async t => {
    const pending = deferred();
    let removed = 0;
    let aborted = 0;
    let opened = 0;
    const handle = { async createWritable() { opened++; return outcome === "writable" ? pending.promise : { async abort() { aborted++; } }; } };
    const directory = {
      async getFileHandle() { return outcome === "writable" ? handle : pending.promise; },
      async getDirectoryHandle() { return pending.promise; }
    };
    const parent = {
      async getDirectoryHandle(name, options) {
        if (!options?.create) throw Object.assign(new Error("missing"), { name: "NotFoundError" });
        return directory;
      },
      async removeEntry() { removed++; }
    };
    const { get, workers } = await setup(t, `cancel-${outcome}`, { showDirectoryPicker: async () => parent });
    const old = await selected(get, workers, "old.zip");
    get("save").value = "disk";
    get("save").listeners.get("change")();
    await get("convert").onclick();
    const request = old.onmessage({ data: outcome === "directory" ? { type: "directory", name: "nested/" } : { type: "open-file", name: "old.bin" } });
    await setImmediate();
    await get("cancel").onclick();
    get("file").files = [{ name: "replacement.zip" }];
    get("file").onchange();
    const replacement = workers.at(-1);
    if (outcome === "error") pending.reject(new Error("old request failed"));
    else if (outcome === "writable") pending.resolve({ async abort() { aborted++; } });
    else pending.resolve(outcome === "handle" ? handle : directory);
    await request;
    assert.equal(removed, 1);
    assert.equal(replacement.terminated, false);
    assert.deepEqual(replacement.messages.map(message => message.type), ["inspect"]);
    assert.equal(opened, outcome === "writable" ? 1 : 0);
    assert.equal(aborted, outcome === "writable" ? 1 : 0);
    await old.onmessage({ data: { type: "progress", message: "stale progress" } });
    await old.onerror({ message: "stale worker failure" });
    assert.equal(replacement.terminated, false);
    assert.equal(get("log").textContent, "");
    await inspect(replacement, 1);
    assert.equal(get("archive-name").textContent, "replacement.zip");
  });
}

test("cancelling a conversion returns keyboard focus to the ZIP chooser", async t => {
  const { get, workers } = await setup(t, "cancel-focus");
  await selected(get, workers, "first.zip");
  await get("convert").onclick();
  assert.equal(get("cancel").hidden, false);
  document.activeElement = get("cancel");
  get("choose").focus = () => {
    assert.equal(get("drop").hidden, false);
    assert.equal(get("choose").disabled, false);
    document.activeElement = get("choose");
  };
  await get("cancel").onclick();
  assert.equal(document.activeElement, get("choose"));
});

test("cancel cleanup preserves focus moved to the language switch", async t => {
  const cleanup = deferred();
  const { get, workers } = await setup(t, "cancel-cleanup-focus", {
    showSaveFilePicker: async () => ({ async createWritable() { return { abort: () => cleanup.promise }; } })
  });
  await selected(get, workers, "first.zip");
  await get("convert").onclick();
  document.activeElement = get("cancel");
  get("choose").focus = () => { assert.fail("focus should stay on the language switch"); };
  const cancelling = get("cancel").onclick();
  document.activeElement = get("locale");
  cleanup.resolve();
  await cancelling;
  assert.equal(document.activeElement, get("locale"));
});

for (const type of ["write", "close-file", "complete"]) {
  for (const reject of [false, true]) {
    test(`late ${type} ${reject ? "failure" : "success"} cannot acknowledge or complete a new job`, async t => {
      const pending = deferred();
      const sink = { write: () => pending.promise, close: () => pending.promise, async abort() {} };
      const { get, workers } = await setup(t, `io-${type}-${reject}`, { showSaveFilePicker: async () => ({ createWritable: async () => sink }) });
      const old = await selected(get, workers, "old.zip");
      get("save").value = "zip";
      get("save").listeners.get("change")();
      await get("convert").onclick();
      const request = old.onmessage({ data: { type, bytes: new Uint8Array([1]), mode: "zip", outputName: "old.elf", size: 1 } });
      if (type === "complete") await old.onerror({ message: "old worker stopped" });
      else {
        assert.equal(get("cancel").hidden, false);
        await get("cancel").onclick();
      }
      get("file").files = [{ name: "replacement.zip" }];
      get("file").onchange();
      const replacement = workers.at(-1);
      if (reject) pending.reject(new Error("old I/O failed"));
      else pending.resolve();
      await request;
      assert.equal(replacement.terminated, false);
      assert.deepEqual(replacement.messages.map(message => message.type), ["inspect"]);
      assert.equal(get("done").hidden, true);
      assert.equal(get("convert").disabled, true);
    });
  }
}

for (const stage of ["write", "close-file"]) {
  test(`streamed ${stage} failures identify the nested output and clean up`, async t => {
    let removed = 0;
    let aborted = 0;
    let parentLookups = 0;
    const reason = `${stage} failed`;
    const sink = {
      async write() { if (stage === "write") throw new Error(reason); },
      async close() { if (stage === "close-file") throw new Error(reason); },
      async abort() { aborted++; }
    };
    const nested = { async getFileHandle(name) {
      assert.equal(name, "game.elf");
      return { async createWritable() { return sink; } };
    } };
    const output = { async getDirectoryHandle(name, options) {
      assert.equal(name, "nested");
      assert.equal(options?.create, true);
      return nested;
    } };
    const parent = {
      async getDirectoryHandle(_name, options) {
        parentLookups++;
        if (!options?.create) throw Object.assign(new Error("missing"), { name: "NotFoundError" });
        return output;
      },
      async removeEntry() { removed++; }
    };
    const { get, workers } = await setup(t, `streamed-${stage}-filename`, { showDirectoryPicker: async () => parent });
    const worker = await selected(get, workers, "game.zip");
    get("save").value = "disk";
    get("save").listeners.get("change")();
    await get("convert").onclick();
    await worker.onmessage({ data: { type: "open-file", name: "nested/game.elf" } });
    await worker.onmessage({ data: stage === "write"
      ? { type: "write", bytes: new Uint8Array([1]) }
      : { type: "close-file" } });

    const expected = locale => translate(locale, "cannotWriteFile", { name: "nested/game.elf", message: reason });
    assert.equal(get("error").children[0].textContent, expected("en"));
    assert.equal(get("error").children[0].textContent.split("nested/game.elf").length - 1, 1);
    assert.equal(aborted, 1);
    assert.equal(removed, 1);
    assert.equal(parentLookups, 2);
    selectLanguage(get, "de");
    assert.equal(get("error").children[0].textContent, expected("de"));
  });
}

for (const outcome of ["saved", "failed"]) {
  test(`final ZIP close reports ${outcome} even if a late Cancel click arrives`, async t => {
    const pending = deferred();
    const sink = new WritableStream({ close: () => pending.promise }).getWriter();
    const { get, workers } = await setup(t, `final-zip-close-${outcome}`, {
      showSaveFilePicker: async () => ({ createWritable: async () => sink })
    });
    const current = await selected(get, workers, "app.zip");
    await get("convert").onclick();
    assert.equal(get("cancel").hidden, false);
    document.activeElement = get("locale");
    const complete = current.onmessage({ data: {
      type: "complete", mode: "zip", outputName: "app.elf", size: 1, apps: 1, release: "v1-test"
    } });
    await setImmediate();
    const cancelWasHidden = get("cancel").hidden;
    assert.equal(get("result-announcement").textContent, "");
    const cancel = get("cancel").onclick();
    if (outcome === "failed") pending.reject(new Error("Cannot commit ZIP"));
    else pending.resolve();
    await Promise.all([complete, cancel]);

    assert.equal(get("done").hidden, outcome === "failed");
    assert.equal(get("error").hidden, outcome === "saved");
    if (outcome === "failed") assert.equal(get("error").children[0].textContent,
      translate("en", "cannotWriteFile", { name: "app-linux.zip", message: "Cannot commit ZIP" }));
    assert.equal(cancelWasHidden, true);
    if (outcome === "saved") {
      assert.equal(document.activeElement, get("locale"));
      assert.match(get("result-announcement").textContent, /Conversion complete.*ZIP saved to disk/u);
      selectLanguage(get, "de");
      assert.equal(document.documentElement.lang, "de");
      assert.match(get("result-info").textContent, /ZIP auf Datenträger gespeichert/u);
      assert.equal(document.activeElement, get("locale"));
    }
    assert.equal(get("result-announcement").textContent, "");
  });
}

for (const mode of ["zip", "disk"]) {
  for (const outcome of ["success", "cancelled", "denied"]) {
    test(`preparation progress is visible while the ${mode} picker is pending (${outcome})`, async t => {
      const picker = deferred();
      const { get, workers } = await setup(t, `preparation-${mode}-${outcome}`, {
        showSaveFilePicker: () => picker.promise,
        showDirectoryPicker: () => picker.promise
      });
      const current = await selected(get, workers, "first.zip");
      get("save").value = mode;
      get("save").listeners.get("change")();
      assert.equal(get("status").dataset.inspectionComplete, "");

      const converting = get("convert").onclick();
      assert.equal(get("status").hidden, false);
      assert.equal(get("status").dataset.inspectionComplete, undefined);
      assert.equal(get("phase").textContent, translate("en", "phasePreparingConversion"));
      assert.equal(get("progress").value, undefined);
      assert.deepEqual(current.messages.map(message => message.type), ["inspect"]);

      if (outcome === "success") {
        picker.resolve({
          async createWritable() { return {}; },
          async getDirectoryHandle(name, options) {
            if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
            return { name };
          }
        });
      } else {
        picker.reject(new DOMException(outcome, outcome === "cancelled" ? "AbortError" : "NotAllowedError"));
      }
      await converting;

      assert.equal(get("status").hidden, outcome !== "success");
      assert.deepEqual(current.messages.map(message => message.type),
        outcome === "success" ? ["inspect", "convert"] : ["inspect"]);
      if (outcome !== "success") {
        assert.equal(get("error").hidden, outcome === "cancelled");
        assert.equal(get("selection").hidden, false);
        assert.equal(get("convert").disabled, false);
      }
    });
  }
}

for (const stage of ["picker", "writable", "root"]) {
  test(`a late ${stage} result cleans only the obsolete output`, async t => {
    const pending = deferred();
    let aborted = 0;
    let removed = 0;
    let opened = 0;
    const handle = { async createWritable() { opened++; return stage === "writable" ? pending.promise : { async abort() { aborted++; } }; } };
    const parent = {
      async getDirectoryHandle(name, options) {
        if (!options?.create) throw Object.assign(new Error("missing"), { name: "NotFoundError" });
        return pending.promise;
      },
      async removeEntry() { removed++; }
    };
    const { get, workers } = await setup(t, `late-${stage}`, {
      showSaveFilePicker: async () => stage === "picker" ? pending.promise : handle,
      showDirectoryPicker: async () => parent
    });
    const old = await selected(get, workers, "old.zip");
    get("save").value = stage === "root" ? "disk" : "zip";
    get("save").listeners.get("change")();
    const converting = get("convert").onclick();
    await setImmediate();
    await old.onerror({ message: "old worker stopped" });
    get("file").files = [{ name: "replacement.zip" }];
    get("file").onchange();
    const replacement = workers.at(-1);
    pending.resolve(stage === "picker" ? handle : stage === "writable" ? { async abort() { aborted++; } } : {});
    await converting;
    assert.equal(replacement.terminated, false);
    assert.deepEqual(replacement.messages.map(message => message.type), ["inspect"]);
    assert.equal(opened, stage === "writable" ? 1 : 0);
    assert.equal(aborted, stage === "writable" ? 1 : 0);
    assert.equal(removed, stage === "root" ? 1 : 0);
  });
}

for (const stage of ["picker", "writable"]) {
  test(`a late ${stage} result preserves a replacement conversion's ZIP sink`, async t => {
    const pending = deferred();
    let aborted = 0;
    let opened = 0;
    const writes = [];
    const obsolete = { async abort() { aborted++; } };
    const handle = { async createWritable() { opened++; return stage === "writable" ? pending.promise : obsolete; } };
    const replacementSink = { async write(bytes) { writes.push([...bytes]); }, async close() {}, async abort() { assert.fail("replacement ZIP was aborted"); } };
    let pickers = 0;
    const { get, workers } = await setup(t, `replacement-sink-${stage}`, {
      showSaveFilePicker: async () => ++pickers === 1
        ? stage === "picker" ? pending.promise : handle
        : { async createWritable() { return replacementSink; } }
    });
    const old = await selected(get, workers, "old.zip");
    const converting = get("convert").onclick();
    await setImmediate();
    await old.onerror({ message: "old worker stopped" });
    const replacement = await selected(get, workers, "replacement.zip");
    await get("convert").onclick();
    pending.resolve(stage === "picker" ? handle : obsolete);
    await converting;

    await replacement.onmessage({ data: { type: "write", bytes: new Uint8Array([1, 2, 3]) } });
    assert.deepEqual(writes, [[1, 2, 3]]);
    assert.equal(replacement.terminated, false);
    assert.deepEqual(replacement.messages.map(message => message.type), ["inspect", "convert", "written"]);
    assert.equal(opened, stage === "writable" ? 1 : 0);
    assert.equal(aborted, stage === "writable" ? 1 : 0);
    await replacement.onmessage({ data: { type: "complete", mode: "zip", outputName: "replacement.elf", size: 3, apps: 1, release: "v1-test" } });
    assert.equal(get("done").hidden, false);
    assert.equal(get("error").hidden, true);
  });
}

for (const kind of ["batch", "single", "folder"]) {
  test("finished " + kind + " output follows a language change", async t => {
    let folderName;
    let removals = 0;
    const directory = {
      async getDirectoryHandle(name, options) {
        if (!options?.create) throw Object.assign(new Error("missing"), { name: "NotFoundError" });
        folderName = name;
        return {};
      },
      async removeEntry() { removals++; }
    };
    const { get, workers } = await setup(t, "result-locale-" + kind, { showDirectoryPicker: async () => directory });
    const inputs = kind === "batch" ? [{ name: "first.zip" }, { name: "second.zip" }] : [{ name: "first.zip" }];
    get("file").files = inputs;
    get("file").onchange();
    const worker = workers[0];
    await inspect(worker, inputs.length);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    if (kind === "folder") {
      get("save").value = "disk";
      get("save").listeners.get("change")();
    }
    await get("convert").onclick();
    assert.equal(worker.messages.at(-1).type, "convert");
    await worker.onmessage({ data: {
      type: "complete", mode: worker.messages.at(-1).mode, blob: kind === "folder" ? null : new Blob([new Uint8Array(5)]),
      outputName: kind === "batch" ? "anyps5-apps" : "main.elf", size: 5, release: "v1-test", apps: inputs.length,
      revision: "0123456789abcdef0123456789abcdef01234567"
    } });
    assert.equal(get("done").hidden, false);
    assert.match(get("result-info").textContent, /v1-test \(0123456789abcdef0123456789abcdef01234567\)/u);
    const href = get("download").href;
    const download = get("download").download;
    if (kind !== "folder") assert.equal(download, kind === "batch" ? "anyps5-linux-apps.zip" : "first-linux.zip");
    const note = get("result-note");
    const tag = readFileSync(new URL("../index.html", import.meta.url), "utf8").match(/<p id="result-note"[^>]*>/u)[0];
    const i18nKey = tag.match(/\bdata-i18n="([^"]+)"/u)?.[1];
    if (i18nKey) {
      note.dataset = { i18n: i18nKey };
      document.querySelectorAll = selector => selector === "[data-i18n]" ? [note] : [];
    }
    if (kind === "folder") {
      assert.equal(folderName, "first-linux");
      document.querySelector = () => ({ value: "windows" });
    }
    selectLanguage(get, "de");
    assert.equal(document.documentElement.lang, "de");
    assert.match(get("result-info").textContent, /^Linux · /u);
    assert.match(get("result-info").textContent, /Systembibliotheken/);
    assert.match(get("result-info").textContent, /v1-test \(0123456789abcdef0123456789abcdef01234567\)/u);
    if (kind === "folder") {
      assert.match(get("result-info").textContent, /Gespeichert in first-linux\//);
      assert.match(get("result-info").textContent, /chmod \+x "main\.elf"/);
      assert.equal(note.hidden, true);
      assert.equal(get("download").hidden, true);
    } else {
      assert.equal(get("download").href, href);
      assert.equal(get("download").download, download);
      assert.equal(get("download").hidden, false);
      assert.match(note.textContent, kind === "batch" ? /chmod \+x \*\/\*\.elf/ : /Entpacke das gesamte ZIP/);
    }
    get("change").onclick();
    assert.equal(get("done").hidden, true);
    assert.equal(removals, 0);
  });
}

test("long Unicode input names retain a complete stem prefix and ZIP target suffix", async t => {
  const { get, workers } = await setup(t, "zip-name-byte-limit");
  const stem = "倉".repeat(26) + "é";
  const worker = await selected(get, workers, stem + "庫.zip");
  await get("convert").onclick();
  await worker.onmessage({ data: {
    type: "complete", mode: "memory", blob: new Blob([new Uint8Array(5)]),
    outputName: "main.elf", size: 5, release: "v1-test", apps: 1
  } });
  assert.equal(get("download").download, stem + "-linux.zip");
});

for (const mode of ["memory", "zip", "disk"]) {
  test(`folder names ending in .zip stay literal for ${mode} output`, async t => {
    let suggestedName;
    const created = [];
    const parent = {
      async getDirectoryHandle(name, options) {
        if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
        created.push(name);
        return {};
      }
    };
    const { get, workers } = await setup(t, `folder-literal-zip-${mode}`, {
      showSaveFilePicker: mode === "zip" ? async options => {
        suggestedName = options.suggestedName;
        return { async createWritable() { return {}; } };
      } : undefined,
      showDirectoryPicker: mode === "disk" ? async () => parent : undefined
    });
    get("folder").files = [{ name: "eboot.bin", webkitRelativePath: "Demo.zip/eboot.bin" }];
    get("folder").onchange();
    const worker = workers[0];
    await inspect(worker, 1, []);
    get("save").value = mode;
    get("save").listeners.get("change")();
    await get("convert").onclick();

    if (mode === "memory") {
      await worker.onmessage({ data: {
        type: "complete", mode, blob: new Blob(["output"]), outputName: "eboot.bin", size: 6, release: "v1-test", apps: 1
      } });
      assert.equal(get("download").download, "Demo.zip-linux.zip");
    } else if (mode === "zip") {
      assert.equal(suggestedName, "Demo.zip-linux.zip");
    } else {
      assert.deepEqual(created, ["Demo.zip-linux"]);
    }
  });
}

test("ZIP archive suffix removal remains case insensitive", async t => {
  const { get, workers } = await setup(t, "uppercase-zip-suffix");
  const worker = await selected(get, workers, "Demo.ZIP");
  await get("convert").onclick();
  await worker.onmessage({ data: {
    type: "complete", mode: "memory", blob: new Blob(["output"]), outputName: "eboot.bin", size: 6, release: "v1-test", apps: 1
  } });
  assert.equal(get("download").download, "Demo-linux.zip");
});

test("selected batch details follow a language switch", async t => {
  const { get, workers } = await setup(t, "locale-selected-batch");
  const names = ["first.zip", "second.zip"];
  get("file").files = names.map(name => ({ name }));
  get("file").onchange();
  await inspect(workers[0], names.length);
  const rows = () => get("app-list").children.map(row => row.children.map(cell => cell.textContent));
  assert.equal(get("archive-name").textContent, "2 app ZIPs");
  assert.deepEqual(rows(), names.map(name => [name, "1 file · 1.0 KiB expanded · 0 modules · 1.0 KiB selected for conversion"]));

  selectLanguage(get, "de");
  assert.equal(document.documentElement.lang, "de");
  assert.equal(get("archive-name").textContent, "2 App-ZIPs");
  assert.deepEqual(rows(), names.map(name => [name, "1 Datei · 1.0 KiB entpackt · 0 Module · 1.0 KiB zur Konvertierung"]));
});

test("batch rows show only detected roots and translate them without reinspection", async t => {
  const { get, workers } = await setup(t, "batch-detected-roots");
  get("file").files = [{ name: "rooted.zip" }, { name: "rootless.zip" }];
  get("file").onchange();
  const worker = workers[0];
  const base = { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024, windowsSelectedBytes: 1024, warnings: [] };
  await worker.onmessage({ data: { type: "inspected", index: 0, summary: { ...base, root: "GameA/" } } });
  await worker.onmessage({ data: { type: "inspected", index: 1, summary: { ...base, root: "" } } });
  await worker.onmessage({ data: { type: "inspection-complete" } });

  const details = () => get("app-list").children.map(row => row.children[1].textContent);
  assert.match(details()[0], /Root: GameA\/$/u);
  assert.doesNotMatch(details()[1], /Root:/u);
  selectLanguage(get, "de");
  assert.match(details()[0], /Wurzel: GameA\/$/u);
  assert.doesNotMatch(details()[1], /Wurzel:/u);
  assert.equal(workers.length, 1);
});

test("batch rows mark only pending module counts as provisional", async t => {
  const { get, workers } = await setup(t, "pending-module-counts");
  get("file").files = [{ name: "first.zip" }, { name: "second.zip" }];
  get("file").onchange();
  const worker = workers[0];
  for (const index of [0, 1]) {
    const summary = { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024, windowsSelectedBytes: 1024,
      pendingSelf: index === 0, pendingModules: index === 0, warnings: [] };
    await worker.onmessage({ data: { type: "inspected", index, summary } });
  }
  await worker.onmessage({ data: { type: "inspection-complete" } });
  const rows = get("app-list").children;
  assert.match(rows[0].children[1].textContent, /≥ 0 modules · ≥ 1\.0 KiB selected for conversion$/u);
  assert.match(rows[1].children[1].textContent, /· 0 modules · 1\.0 KiB selected for conversion$/u);
});

test("batch rows show active-target selected bytes and provisional markers", async t => {
  const { get, workers } = await setup(t, "batch-target-selected-bytes");
  let target = "linux";
  document.querySelector = () => ({ value: target });
  const setTarget = value => {
    target = value;
    get("target").listeners.get("change")();
  };
  const names = ["first.zip", "second.zip"];
  get("file").files = names.map(name => ({ name }));
  get("file").onchange();
  const worker = workers[0];
  const summaries = [
    { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024, windowsSelectedBytes: 2048, pendingSelf: true, warnings: [] },
    { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 4096, windowsSelectedBytes: 8192, pendingSelf: false, warnings: [] }
  ];
  for (const [index, summary] of summaries.entries()) await worker.onmessage({ data: { type: "inspected", index, summary } });
  await worker.onmessage({ data: { type: "inspection-complete" } });

  const details = () => get("app-list").children.map(row => row.children[1].textContent);
  assert.deepEqual(details(), [
    "1 file · 1.0 KiB expanded · 0 modules · ≥ 1.0 KiB selected for conversion",
    "1 file · 1.0 KiB expanded · 0 modules · 4.0 KiB selected for conversion"
  ]);
  assert.match(get("archive-info").textContent, /≥ 5\.0 KiB/u);

  setTarget("windows");
  assert.deepEqual(details(), [
    "1 file · 1.0 KiB expanded · 0 modules · ≥ 2.0 KiB selected for conversion",
    "1 file · 1.0 KiB expanded · 0 modules · 8.0 KiB selected for conversion"
  ]);
  assert.match(get("archive-info").textContent, /≥ 10\.0 KiB/u);
  selectLanguage(get, "de");
  assert.deepEqual(details(), [
    "1 Datei · 1.0 KiB entpackt · 0 Module · ≥ 2.0 KiB zur Konvertierung",
    "1 Datei · 1.0 KiB entpackt · 0 Module · 8.0 KiB zur Konvertierung"
  ]);
  assert.equal(workers.length, 1);
});

test("batch rows identify target blockers per archive and clear them for Linux", async t => {
  const { get, workers } = await setup(t, "batch-target-blockers");
  let target = "windows";
  document.querySelector = () => ({ value: target });
  const setTarget = value => {
    target = value;
    get("target").listeners.get("change")();
  };
  get("file").files = [{ name: "game.zip" }, { name: "game.zip" }];
  get("file").onchange();
  const worker = workers[0];
  const summary = index => ({ files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024,
    windowsSelectedBytes: index === 0 ? 512 * 1024 ** 2 + 1 : 1024,
    windowsIconTooLarge: index === 1, warnings: [] });
  await worker.onmessage({ data: { type: "inspected", index: 0, summary: summary(0) } });
  await worker.onmessage({ data: { type: "inspected", index: 1, summary: summary(1) } });
  await worker.onmessage({ data: { type: "inspection-complete" } });

  const rows = () => get("app-list").children;
  assert.deepEqual(rows().map(row => row.children[0].textContent), [
    translate("en", "appRowLabel", { name: "game.zip", index: 1 }),
    translate("en", "appRowLabel", { name: "game.zip", index: 2 })
  ]);
  assert.equal(rows()[0].children[2].textContent, translate("en", "conversionTooLargeHint", { target: "windows" }));
  assert.equal(rows()[1].children[2].textContent, translate("en", "iconTooLargeHint"));
  assert.equal(get("convert").disabled, true);

  selectLanguage(get, "de");
  assert.equal(rows()[0].children[2].textContent, translate("de", "conversionTooLargeHint", { target: "windows" }));
  setTarget("linux");
  assert.deepEqual(rows().map(row => row.children.length), [2, 2]);
});

test("a visible error follows a language switch", async t => {
  const { get } = await setup(t, "locale-error", { fetch: async () => ({ ok: false, status: 404 }) });
  assert.equal(get("error").hidden, false);
  assert.equal(get("error").children[0].textContent, "Cannot load release information (404). release.json is generated during the site build, so it is missing when serving demo/web directly.");
  selectLanguage(get, "de");
  assert.equal(document.documentElement.lang, "de");
  assert.equal(get("error").children[0].textContent, "Release-Informationen können nicht geladen werden (404). release.json wird während des Site-Builds erzeugt und fehlt deshalb, wenn demo/web direkt bereitgestellt wird.");
  selectLanguage(get, "ar");
  assert.equal(document.documentElement.lang, "ar");
  assert.equal(document.documentElement.dir, "rtl");
  assert.match(get("error").children[0].textContent, /\p{Script=Arabic}.*404/u);
  selectLanguage(get, "fr");
  assert.equal(document.documentElement.lang, "fr");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "Impossible de charger les informations de version (404). release.json est généré lors de la génération du site ; il est donc absent quand demo/web est servi directement.");
  selectLanguage(get, "pt-BR");
  assert.equal(document.documentElement.lang, "pt-BR");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "Não foi possível carregar as informações da versão (404). O release.json é gerado durante o build do site, por isso não existe quando demo/web é servido diretamente.");
  selectLanguage(get, "ru");
  assert.equal(document.documentElement.lang, "ru");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "Не удалось загрузить информацию о релизе (404). release.json создаётся при сборке сайта, поэтому его нет при прямой раздаче demo/web.");
  selectLanguage(get, "tr");
  assert.equal(document.documentElement.lang, "tr");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "Sürüm bilgileri yüklenemiyor (404). release.json site derlemesi sırasında oluşturulur, bu nedenle demo/web doğrudan sunulduğunda eksiktir.");
  selectLanguage(get, "es");
  assert.equal(document.documentElement.lang, "es");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "No se puede cargar la información de la versión (404). release.json se genera durante la compilación del sitio, por lo que falta al servir demo/web directamente.");
  selectLanguage(get, "en");
  assert.equal(document.documentElement.lang, "en");
  assert.equal(document.documentElement.dir, "ltr");
  assert.equal(get("error").children[0].textContent, "Cannot load release information (404). release.json is generated during the site build, so it is missing when serving demo/web directly.");
});

test("expanded failure details stay open across interface updates", async t => {
  const { get } = await setup(t, "expanded-failure-details", { fetch: async () => ({ ok: false, status: 404 }) });
  const error = get("error");
  assert.equal(error.hidden, false);
  const details = error.children[1];
  const summary = details.children[0];
  details.open = true;

  selectLanguage(get, "de");
  assert.equal(error.children[1], details);
  assert.equal(details.children[0], summary);
  assert.equal(details.open, true);
  assert.equal(summary.textContent, translate("de", "failureDetails"));

  get("save").listeners.get("change")();
  assert.equal(error.children[1], details);
  assert.equal(details.open, true);

  get("file").files = [{ name: "readme.txt" }];
  get("file").onchange();
  await setImmediate();
  assert.notEqual(error.children[1], details);
  assert.equal(Boolean(error.children[1].open), false);
});

test("failure report downloads match the visible locale and release every temporary URL", async t => {
  let fetchCalls = 0;
  const { get, workers } = await setup(t, "failure-report-download", {
    fetch: async () => {
      fetchCalls++;
      return validReleaseResponse();
    }
  });
  const created = [];
  const revoked = [];
  const anchors = [];
  const doc = document;
  const originalCreate = URL.createObjectURL;
  const originalRevoke = URL.revokeObjectURL;
  const originalElement = doc.createElement;
  let nextUrl = 1;
  URL.createObjectURL = blob => {
    created.push(blob);
    return `blob:failure-${nextUrl++}`;
  };
  URL.revokeObjectURL = url => revoked.push(url);
  doc.createElement = tag => {
    const element = originalElement(tag);
    if (tag === "a") element.click = () => anchors.push(element);
    return element;
  };
  t.after(() => {
    URL.createObjectURL = originalCreate;
    URL.revokeObjectURL = originalRevoke;
    doc.createElement = originalElement;
  });

  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  for (let line = 1; line <= 160; line++) {
    await workers[0].onmessage({ data: { type: "progress", message: `log ${line}` } });
  }
  await workers[0].onmessage({ data: { type: "error", message: "worker failed" } });
  const details = get("error").children[1];
  const report = details.children[1];
  const download = details.children[2];
  assert.equal(download.textContent, translate("en", "downloadFailureReport"));
  const requestsBeforeDownload = fetchCalls;
  assert.match(report.textContent, /log 11/u);
  assert.match(report.textContent, /log 160/u);
  assert.doesNotMatch(report.textContent, /log 10(?:\n|$)/u);

  download.onclick();
  assert.equal(anchors[0].download, "anyps5-failure-report.txt");
  assert.equal(await created[0].text(), report.textContent);

  selectLanguage(get, "de");
  assert.equal(download.textContent, translate("de", "downloadFailureReport"));
  download.onclick();
  assert.equal(await created[1].text(), report.textContent);
  assert.equal(fetchCalls, requestsBeforeDownload);
  assert.deepEqual(revoked, []);

  get("change").onclick();
  assert.deepEqual(revoked, ["blob:failure-1", "blob:failure-2"]);
});

for (const [mode, toIntel] of [["memory", true], ["disk", false]]) {
  test(`failure reports capture ${mode} and Intel conversion settings`, async t => {
    const folders = new Set();
    const directory = {
      async getDirectoryHandle(name, options) {
        if (folders.has(name)) return {};
        if (options?.create) { folders.add(name); return {}; }
        throw Object.assign(new Error("missing"), { name: "NotFoundError" });
      },
      async removeEntry(name) { folders.delete(name); }
    };
    const { get, workers } = await setup(t, `failure-settings-${mode}`, mode === "disk"
      ? { showDirectoryPicker: async () => directory }
      : {});
    document.querySelector = () => ({ value: "linux" });
    get("save").value = mode;
    get("intel").checked = toIntel;
    const worker = await selected(get, workers, "settings.zip");
    await get("convert").onclick();
    assert.equal(worker.messages.at(-1).mode, mode);
    assert.equal(worker.messages.at(-1).toIntel, toIntel);
    await worker.onmessage({ data: { type: "error", message: "conversion failed" } });
    let report = get("error").children[1].children[1].textContent;
    assert.ok(report.includes(translate("en", "reportMode", { mode })));
    assert.ok(report.includes(translate("en", "reportIntel", { enabled: String(toIntel) })));
    selectLanguage(get, "de");
    report = get("error").children[1].children[1].textContent;
    assert.ok(report.includes(translate("de", "reportMode", { mode })));
    assert.ok(report.includes(translate("de", "reportIntel", { enabled: String(toIntel) })));

    get("change").onclick();
    const replacement = await selected(get, workers, "before-conversion.zip");
    await replacement.onmessage({ data: { type: "error", message: "inspection failed" } });
    report = get("error").children[1].children[1].textContent;
    assert.ok(!report.includes(translate("de", "reportMode", { mode })));
    assert.ok(!report.includes(translate("de", "reportIntel", { enabled: String(toIntel) })));
  });
}

test("simple failures do not show a failure report download", async t => {
  const { get, workers } = await setup(t, "simple-failure-no-report-download", {
    fetch: () => new Promise(() => {})
  });
  const doc = document;
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1, []);
  doc.querySelector = () => ({ value: "" });
  get("current-file").textContent = "";
  await workers[0].onmessage({ data: { type: "error", message: "simple failure" } });
  assert.equal(get("error").children.length, 1);
});

test("conversion failures use the verified worker release and ignore a late prior release", async t => {
  const { get, workers } = await setup(t, "verified-release-failure-context", {
    fetch: async () => ({ ok: true, json: async () => ({
      ...releaseManifest(1024, 1024, "v1-preview")
    }) })
  });
  const first = await selected(get, workers, "first.zip");
  await get("convert").onclick();
  const revision = "0123456789abcdef0123456789abcdef01234567";
  await first.onmessage({ data: { type: "verified-release", release: { tag: "v1.2.3", revision } } });
  await first.onmessage({ data: { type: "error", message: "converter load failed" } });
  let report = get("error").children[1].children[1].textContent;
  assert.match(report, new RegExp(`Libraries: v1\\.2\\.3 \\(${revision}\\)`, "u"));
  assert.doesNotMatch(report, /v1-preview/u);

  get("change").onclick();
  const replacement = await selected(get, workers, "replacement.zip");
  await first.onmessage({ data: { type: "verified-release", release: { tag: "v9-late", revision } } });
  await get("convert").onclick();
  await replacement.onmessage({ data: { type: "error", message: "failed before verification" } });
  report = get("error").children[1].children[1].textContent;
  assert.match(report, /Advertised libraries: v1-preview/u);
  assert.doesNotMatch(report, /v1\.2\.3|v9-late/u);
});

for (const stage of ["inspection", "conversion"]) {
  test(`failure details translate the recorded ${stage} progress`, async t => {
    const { get, workers } = await setup(t, `locale-failure-progress-${stage}`);
    get("file").files = [{ name: "first.zip" }, { name: "second.zip" }];
    get("file").onchange();
    const worker = workers[0];
    if (stage === "conversion") {
      await inspect(worker, 2);
      get("acknowledge").checked = true;
      get("acknowledge").listeners.get("change")();
      await get("convert").onclick();
      await worker.onmessage({ data: { type: "progress", stage: 0, appCount: 2, appIndex: 1, appName: "second.zip", input: "eboot.bin" } });
    }
    await worker.onmessage({ data: { type: "error", message: "worker failed" } });
    const report = get("error").children[1].children[1];
    for (const locale of ["en", "de"]) {
      const phase = stage === "inspection" ? translate(locale, "inspectingFiles")
        : translate(locale, "appProgress", { index: 2, count: 2, phase: translate(locale, "stage0") });
      const input = stage === "inspection" ? translate(locale, "inspectingBatch", { count: 2 }) : "second.zip · eboot.bin";
      assert.ok(report.textContent.includes(translate(locale, "reportPhase", { phase })));
      assert.ok(report.textContent.includes(translate(locale, "reportInput", { input })));
      if (locale === "en") selectLanguage(get, "de");
    }
  });
}

test("a browser that denies direct ZIP writes explains how to continue", async t => {
  const denied = Object.assign(new Error("createWritable blocked"), { name: "NotAllowedError" });
  const { get, workers } = await setup(t, "write-denied", {
    showSaveFilePicker: async () => ({ createWritable: async () => { throw denied; } })
  });
  assert.equal(get("save").value, "zip");
  const current = await selected(get, workers, "first.zip");
  assert.equal(get("convert").disabled, false);
  await get("convert").onclick();
  const message = get("error").children[0]?.textContent ?? get("error").textContent;
  assert.match(message, /desktop Chrome or Edge/);
  assert.doesNotMatch(message, /createWritable/);
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
  assert.equal(current.terminated, false);

  get("save").value = "memory";
  get("save").listeners.get("change")();
  await get("convert").onclick();
  assert.equal(get("error").hidden, true);
  assert.deepEqual(current.messages.map(message => message.type), ["inspect", "convert"]);
  assert.equal(current.messages.at(-1).mode, "memory");
});

test("an aborted writable reports the selected ZIP and permits retry", async t => {
  let attempts = 0;
  const reason = "The browser could not open this file for writing.";
  const { get, workers } = await setup(t, "writable-aborted", {
    showSaveFilePicker: async () => ({
      name: "selected.zip",
      async createWritable() {
        if (++attempts === 1) throw new DOMException(reason, "AbortError");
        return {};
      }
    })
  });
  const current = await selected(get, workers, "first.zip");
  await get("convert").onclick();
  assert.equal(get("error").hidden, false);
  assert.equal(get("error").children[0].textContent, "selected.zip: " + reason);
  assert.equal(get("cancel").hidden, true);
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
  assert.equal(current.terminated, false);
  assert.deepEqual(current.messages.map(message => message.type), ["inspect"]);

  await get("convert").onclick();
  assert.equal(get("error").hidden, true);
  assert.deepEqual(current.messages.map(message => message.type), ["inspect", "convert"]);
});

test("Cancel is available while a selected ZIP destination opens", async t => {
  const opening = deferred();
  const pending = deferred();
  let aborted = 0;
  const { get, workers } = await setup(t, "cancel-pending-zip-destination", {
    showSaveFilePicker: async () => ({
      createWritable() {
        opening.resolve();
        return pending.promise;
      }
    })
  });
  const original = await selected(get, workers, "first.zip");
  const converting = get("convert").onclick();
  try {
    await opening.promise;
    assert.equal(get("cancel").hidden, false);
    await get("cancel").onclick();
    assert.equal(original.terminated, true);
    const replacement = await selected(get, workers, "replacement.zip");
    assert.equal(replacement.terminated, false);
  } finally {
    pending.resolve({ async abort() { aborted++; } });
    await converting;
  }
  assert.equal(aborted, 1);
  assert.equal(original.messages.some(message => message.type === "convert"), false);
  assert.equal(get("archive-name").textContent, "replacement.zip");
});

for (const mode of ["zip", "disk"]) {
  for (const reason of ["AbortError", "NotAllowedError"]) {
    for (const moved of [false, true]) {
      test(mode + " " + reason + (moved ? " preserves later focus" : " restores Convert focus"), async t => {
        const picker = deferred();
        const { get, workers } = await setup(t, "picker-focus-" + mode + reason + moved, {
          showSaveFilePicker: () => picker.promise,
          showDirectoryPicker: () => picker.promise
        });
        const worker = await selected(get, workers, "app.zip");
        get("save").value = mode;
        get("save").listeners.get("change")();
        document.body = {};
        const convert = get("convert");
        document.activeElement = convert;
        convert.focus = () => {
          assert.equal(convert.disabled, false);
          document.activeElement = convert;
        };
        const pending = convert.onclick();
        assert.equal(convert.disabled, true);
        document.activeElement = moved ? get("locale") : document.body;
        picker.reject(new DOMException(reason, reason));
        await pending;
        assert.equal(document.activeElement, moved ? get("locale") : convert);
        assert.equal(get("error").hidden, reason === "AbortError");
        assert.equal(worker.terminated, false);
      });
    }
  }
}

test("cancelling the ZIP picker does not report a failure", async t => {
  const { get, workers } = await setup(t, "write-cancelled", {
    showSaveFilePicker: async () => { throw Object.assign(new Error("cancelled"), { name: "AbortError" }); }
  });
  await selected(get, workers, "first.zip");
  await get("convert").onclick();
  assert.equal(get("cancel").hidden, true);
  assert.equal(get("error").hidden, true);
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
});

test("ZIP picker cancellation clears preparation context before a patch failure", async t => {
  let pickerCalls = 0;
  const { get, workers } = await setup(t, "cancelled-picker-clears-progress", {
    showSaveFilePicker: async () => {
      pickerCalls++;
      throw new DOMException("dismissed", "AbortError");
    }
  });
  const worker = await selected(get, workers, "first.zip");
  await get("convert").onclick();

  assert.equal(pickerCalls, 1);
  assert.equal(get("status").hidden, true);
  assert.equal(get("phase").textContent, "");
  assert.equal(get("current-file").textContent, "");
  assert.equal(get("percent").textContent, "");
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
  assert.equal(worker.terminated, false);

  const limit = 1024 * 1024;
  get("patch").files = [new File([" ".repeat(limit + 1)], "bad.toml")];
  await get("patch").onchange();
  await get("convert").onclick();
  assert.equal(pickerCalls, 1);
  assert.equal(get("error").children[0].textContent, translate("en", "patchTooLarge"));
  const report = get("error").children[1].children[1].textContent;
  assert.match(report, /Input: bad\.toml/u);
  assert.doesNotMatch(report, /Phase:/u);
  assert.equal(worker.terminated, false);
});

test("folder creation AbortError is reported and the inspected input can retry", async t => {
  let pickerCalls = 0;
  let createCalls = 0;
  const parent = {
    async getDirectoryHandle(name, options) {
      assert.equal(name, "app-linux");
      if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
      if (++createCalls === 1) throw new DOMException("creation interrupted", "AbortError");
      return {};
    }
  };
  const { get, workers } = await setup(t, "folder-create-abort-retry", {
    showDirectoryPicker: async () => { pickerCalls++; return parent; }
  });
  const worker = await selected(get, workers, "app.zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();
  await get("convert").onclick();

  assert.equal(get("error").hidden, false);
  assert.equal(get("error").children[0].textContent,
    translate("en", "createOutputFolderFailed", { name: "app-linux", message: "creation interrupted" }));
  assert.equal(get("selection").hidden, false);
  assert.equal(get("convert").disabled, false);
  assert.deepEqual(worker.messages.map(message => message.type), ["inspect"]);
  selectLanguage(get, "de");
  assert.equal(get("error").children[0].textContent,
    translate("de", "createOutputFolderFailed", { name: "app-linux", message: "creation interrupted" }));

  await get("convert").onclick();
  assert.equal(pickerCalls, 2);
  assert.equal(createCalls, 2);
  assert.equal(get("error").hidden, true);
  assert.deepEqual(worker.messages.map(message => message.type), ["inspect", "convert"]);
});

for (const stage of ["waiting for the lock", "creating the folder"]) {
  test(`Cancel works while folder output is ${stage}`, async t => {
    const waiting = deferred();
    const resume = deferred();
    let lookups = 0;
    let created = 0;
    const removed = [];
    const waitsForLock = stage === "waiting for the lock";
    const parent = {
      async getDirectoryHandle(name, options) {
        lookups++;
        if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
        waiting.resolve();
        await resume.promise;
        created++;
        return { name };
      },
      async removeEntry(name, options) { removed.push([name, options]); }
    };
    const { get, workers } = await setup(t, `cancel-folder-${stage}`, {
      showDirectoryPicker: async () => parent,
      navigator: { locks: { async request(_name, acquire) {
        if (waitsForLock) {
          waiting.resolve();
          await resume.promise;
        }
        return acquire();
      } } }
    });
    const original = await selected(get, workers, "first.zip");
    get("save").value = "disk";
    get("save").listeners.get("change")();
    const converting = get("convert").onclick();
    try {
      await waiting.promise;
      assert.equal(get("cancel").hidden, false);
      await get("cancel").onclick();
      assert.equal(original.terminated, true);
      const replacement = await selected(get, workers, "replacement.zip");
      assert.equal(replacement.terminated, false);
    } finally {
      resume.resolve();
      await converting;
    }
    assert.equal(lookups, waitsForLock ? 0 : 2);
    assert.equal(created, waitsForLock ? 0 : 1);
    assert.deepEqual(removed, waitsForLock ? [] : [["first-linux", { recursive: true }]]);
    assert.equal(get("cleanup-warning").hidden, true);
    assert.deepEqual(original.messages.map(message => message.type), ["inspect"]);
    assert.equal(get("archive-name").textContent, "replacement.zip");
  });
}

for (const stage of ["during creation", "on lock release", "after replacement", "after replacement failure"]) {
  test(`failed folder removal after cancellation ${stage}`, async t => {
    const waiting = deferred();
    const resume = deferred();
    const removed = [];
    const parent = {
      async getDirectoryHandle(name, options) {
        if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
        if (stage !== "on lock release") {
          waiting.resolve();
          await resume.promise;
        }
        return { name };
      },
      async removeEntry(name, options) {
        removed.push([name, options]);
        throw new Error("busy");
      }
    };
    const { get, workers } = await setup(t, `cancel-removal-${stage}`, {
      showDirectoryPicker: async () => parent,
      navigator: { locks: { async request(_name, acquire) {
        const transaction = await acquire();
        if (stage === "on lock release") {
          waiting.resolve();
          await resume.promise;
        }
        return transaction;
      } } }
    });
    const original = await selected(get, workers, "app.zip");
    get("save").value = "disk";
    get("save").listeners.get("change")();
    const converting = get("convert").onclick();
    await waiting.promise;
    await get("cancel").onclick();
    assert.equal(original.terminated, true);
    const error = get("error");
    assert.equal(error.children[0].textContent, translate("en", "cancelled"));
    const replacement = stage.startsWith("after replacement") && await selected(get, workers, "replacement.zip");
    if (stage === "after replacement failure") await replacement.onerror({ message: "replacement failed" });
    resume.resolve();
    await converting;
    assert.deepEqual(removed, [["app-linux", { recursive: true }]]);
    if (stage === "after replacement failure") {
      assert.equal(error.hidden, false);
      assert.equal(error.children[0].textContent, "replacement failed");
      assert.equal(get("cleanup-warning").hidden, false);
      assert.equal(get("cleanup-warning").textContent, translate("en", "discardFolderFailed", { name: "app-linux", message: "busy" }));
      return;
    }
    if (replacement) {
      assert.equal(replacement.terminated, false);
      assert.equal(get("archive-name").textContent, "replacement.zip");
      assert.equal(error.hidden, true);
      assert.equal(get("cleanup-warning").hidden, false);
      assert.equal(get("cleanup-warning").textContent, translate("en", "discardFolderFailed", { name: "app-linux", message: "busy" }));
      if (stage === "after replacement") {
        selectLanguage(get, "de");
        assert.equal(get("cleanup-warning").textContent, translate("de", "discardFolderFailed", { name: "app-linux", message: "busy" }));
        await get("convert").onclick();
        await replacement.onmessage({ data: { type: "complete", mode: "disk", outputName: "eboot.elf", size: 1, release: "v1-test", apps: 1 } });
        assert.equal(get("done").hidden, false);
        assert.equal(get("error").hidden, true);
        assert.equal(get("cleanup-warning").hidden, false);
        get("change").onclick();
        assert.equal(get("cleanup-warning").hidden, true);
      }
      return;
    }
    for (const locale of ["en", "de"]) {
      if (locale !== "en") selectLanguage(get, locale);
      const warning = translate(locale, "discardFolderFailed", { name: "app-linux", message: "busy" });
      assert.equal(error.hidden, false);
      assert.equal(error.children[0].textContent, translate(locale, "cancelled") + "\n" + warning);
      assert.ok(error.children[1].children[1].textContent.includes(warning));
    }
  });
}

test("a late NotFoundError during folder cleanup stays quiet", async t => {
  const waiting = deferred();
  const resume = deferred();
  let removed = 0;
  const parent = {
    async getDirectoryHandle(name, options) {
      if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
      waiting.resolve();
      await resume.promise;
      return { name };
    },
    async removeEntry() { removed++; throw new DOMException("Folder not found", "NotFoundError"); }
  };
  const { get, workers } = await setup(t, "cancel-folder-cleanup-not-found", { showDirectoryPicker: async () => parent });
  const worker = await selected(get, workers, "app.zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();
  const converting = get("convert").onclick();
  await waiting.promise;
  await get("cancel").onclick();
  resume.resolve();
  await converting;
  assert.equal(removed, 1);
  assert.equal(get("error").children[0].textContent, translate("en", "cancelled"));
  assert.equal(get("cleanup-warning").hidden, true);
});

test("folder output accepts a ZIP name at the filesystem limit", async t => {
  const stem = "a".repeat(233) + "\u{1F4C1}" + "b".repeat(14);
  const encoder = new TextEncoder();
  const created = [];
  const parent = {
    async getDirectoryHandle(name, options) {
      if (encoder.encode(name).length > 255) throw new Error("File name too long");
      if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
      created.push(name);
      return {};
    }
  };
  const { get, workers } = await setup(t, "long-folder-output", { showDirectoryPicker: async () => parent });
  const current = await selected(get, workers, stem + ".zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();

  await get("convert").onclick();

  assert.equal(get("error").hidden, true, get("error").children[0]?.textContent);
  assert.equal(current.messages.at(-1).type, "convert");
  assert.equal(created.length, 1);
  assert.match(created[0], /^a.*-linux$/u);
  assert.equal(created[0], created[0].toWellFormed());
});

test("an existing output folder permits retrying with the same inspected input", async t => {
  let pickers = 0;
  const existingParent = {
    async getDirectoryHandle(name, options) {
      assert.equal(name, "first-linux");
      assert.equal(options?.create, undefined);
      return {};
    }
  };
  const newParent = {
    async getDirectoryHandle(name, options) {
      assert.equal(name, "first-linux");
      if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
      return {};
    }
  };
  const { get, workers } = await setup(t, "retry-output-folder", {
    showDirectoryPicker: async () => ++pickers === 1 ? existingParent : newParent
  });
  const current = await selected(get, workers, "first.zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();
  await get("convert").onclick();
  assert.match(get("error").children[0].textContent, /first-linux already exists/);
  assert.equal(get("selection").hidden, false);
  assert.equal(get("acknowledge").checked, true);
  assert.equal(get("convert").disabled, false);
  assert.equal(current.terminated, false);
  assert.deepEqual(current.messages.map(message => message.type), ["inspect"]);

  await get("convert").onclick();
  assert.equal(get("error").hidden, true);
  assert.deepEqual(current.messages.map(message => message.type), ["inspect", "convert"]);
  assert.equal(current.messages.at(-1).mode, "disk");
});

for (const target of ["windows", "linux"]) {
  test(`${target} batch ZIP results list numbered output folders`, async t => {
    const { get, workers } = await setup(t, `batch-result-note-${target}`);
    document.querySelector = () => ({ value: target });
    get("file").files = [{ name: "game.zip" }, { name: "game.zip" }, { name: "...zip" }];
    get("file").onchange();
    const worker = workers[0];
    await inspect(worker, 3);
    get("acknowledge").checked = true;
    get("acknowledge").listeners.get("change")();
    await get("convert").onclick();
    assert.equal(worker.messages.at(-1).target, target);
    await worker.onmessage({ data: {
      type: "complete", mode: "memory", blob: new Blob(["zip"]),
      outputName: "anyps5-apps", outputFolders: [
        { inputName: "game.zip", folderName: "01-game" },
        { inputName: "game.zip", folderName: "02-game" },
        { inputName: "...zip", folderName: "03-app" }
      ], size: 3, release: "v1-test", apps: 3
    } });
    assert.equal(get("done").hidden, false);
    assert.match(get("result-note").textContent, /Extract the ZIP/u);
    assert.equal(get("result-note").textContent.includes("chmod +x */*.elf"), target === "linux");
    assert.equal(get("result-folders").hidden, false);
    assert.equal(get("result-folders-summary").textContent, "Output folders (3)");
    assert.deepEqual(get("result-folders-list").children.map(item => item.textContent), [
      "game.zip → 01-game", "game.zip → 02-game", "...zip → 03-app"
    ]);

    document.querySelector = () => ({ value: target === "linux" ? "windows" : "linux" });
    selectLanguage(get, "de");
    assert.equal(get("result-note").textContent.includes("chmod +x */*.elf"), target === "linux");
    assert.equal(get("result-folders-summary").textContent, "Ausgabeordner (3)");
    get("change").onclick();
    assert.equal(get("result-folders").hidden, true);
    assert.equal(get("result-folders-list").children.length, 0);
  });
}

test("failure to start conversion still aborts the prepared output", async t => {
  let aborted = 0;
  const { get, workers } = await setup(t, "failed-convert-message", {
    showSaveFilePicker: async () => ({ async createWritable() { return { async abort() { aborted++; } }; } })
  });
  const current = await selected(get, workers, "first.zip");
  current.postMessage = () => { throw new DOMException("Could not start conversion", "DataCloneError"); };
  await get("convert").onclick();
  assert.equal(aborted, 1);
  assert.equal(current.terminated, true);
  assert.equal(get("selection").hidden, true);
  assert.equal(get("cancel").hidden, true);
  assert.match(get("error").children[0].textContent, /Could not start conversion/);
  const report = get("error").children[1].children[1].textContent;
  assert.ok(report.includes(translate("en", "reportPhase", { phase: translate("en", "phasePreparingConversion") })));
  assert.ok(report.includes(translate("en", "reportInput", { input: "first.zip" })));
});

test("batch conversion replaces inspection progress before the worker replies", async t => {
  const { get, workers } = await setup(t, "conversion-initial-progress");
  get("file").files = [{ name: "first.zip" }, { name: "second.zip" }];
  get("file").onchange();
  const worker = workers.at(-1);
  await worker.onmessage({ data: { type: "progress", phaseKey: "inspectingFiles", appName: "second.zip", completed: 1, total: 1 } });
  await inspect(worker, 2);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();

  await get("convert").onclick();

  assert.equal(get("status").hidden, false);
  assert.equal(get("phase").textContent, translate("en", "phasePreparingConversion"));
  assert.equal(get("current-file").textContent, translate("en", "batchArchiveName", { count: 2 }));
  assert.equal(get("progress").value, undefined);
  assert.equal(get("percent").textContent, "");
  selectLanguage(get, "de");
  assert.equal(get("phase").textContent, translate("de", "phasePreparingConversion"));
  assert.equal(get("current-file").textContent, translate("de", "batchArchiveName", { count: 2 }));

  await worker.onmessage({ data: { type: "progress", phaseKey: "phaseDownloadingLibraries", completed: 1, total: 2 } });
  assert.equal(get("phase").textContent, translate("de", "phaseDownloadingLibraries"));
  assert.equal(get("percent").textContent, "50%");
});

for (const supported of [false, true]) {
  test(`Folder output requires Web Locks (${supported})`, async t => {
    const { get } = await setup(t, `folder-locks-${supported}`, {
      showDirectoryPicker() {},
      navigator: supported ? { locks: { request() {} } } : {}
    });
    assert.equal(get("save").querySelector('[value="disk"]').disabled, !supported);
    assert.equal(get("save").querySelector('[value="memory"]').disabled, false);
  });
}

test("the live log and failure details keep the last 150 lines across worker messages", async t => {
  const { get, workers } = await setup(t, "multiline-log");
  get("file").files = [{ name: "first.zip" }];
  get("file").onchange();
  const send = data => workers[0].onmessage({ data });
  const lines = Array.from({ length: 151 }, (_, index) => "line " + index);
  await send({ type: "progress", message: lines.join("\r\n") });
  await send({ type: "progress", appName: "first.zip", message: "done" });
  const expected = [...lines.slice(2), "first.zip: done"].join("\n");
  assert.equal(get("log").textContent, expected);
  await send({ type: "error", message: "conversion failed" });
  const report = get("error").children[1].children[1].textContent;
  assert.ok(report.endsWith("Conversion log (last 150 lines):\n" + expected + "\n\n2 earlier log lines were omitted."));
});

test("batch log labels are retained on every physical line", async t => {
  const { get, workers } = await setup(t, "batch-log-line-labels");
  get("file").files = [{ name: "part-1.zip" }, { name: "part-2.zip" }];
  get("file").onchange();
  const worker = workers[0];
  await inspect(worker, 2, []);
  const lines = Array.from({ length: 151 }, (_, index) => `line ${index + 1}`);
  await worker.onmessage({ data: { type: "progress", appName: "part-2.zip", message: lines.join("\r\n") } });
  await worker.onmessage({ data: { type: "progress", appName: "part-3.zip", message: "final line" } });
  const expected = [...lines.slice(2).map(line => `part-2.zip: ${line}`), "part-3.zip: final line"];
  assert.equal(get("log").textContent, expected.join("\n"));

  await worker.onmessage({ data: { type: "error", message: "conversion failed" } });
  const report = get("error").children[1].children[1].textContent;
  assert.ok(report.endsWith("Conversion log (last 150 lines):\n" + expected.join("\n") + "\n\n2 earlier log lines were omitted."));
});

test("omitted log lines stay localized and reset with a new job", async t => {
  const { get, workers } = await setup(t, "omitted-log-lines");
  const first = await selected(get, workers, "first.zip");
  const lines = Array.from({ length: 152 }, (_, index) => `line ${index + 1}`);
  const separators = ["\r\n", "\n", "\r"];
  for (let start = 0; start < lines.length; start += 19) {
    const batch = lines.slice(start, start + 19);
    const message = batch.reduce((result, line, index) => index ? result + separators[(start + index) % separators.length] + line : line, "");
    await first.onmessage({ data: { type: "progress", message } });
  }
  assert.equal(get("log").textContent, lines.slice(2).join("\n"));
  assert.equal(get("log-omitted").hidden, false);
  assert.equal(get("log-omitted").textContent, translate("en", "omittedLogLines", { count: 2 }));

  selectLanguage(get, "de");
  assert.equal(get("log-omitted").textContent, translate("de", "omittedLogLines", { count: 2 }));
  await first.onmessage({ data: { type: "error", message: "conversion failed" } });
  const report = get("error").children[1].children[1].textContent;
  assert.match(report, /line 3/u);
  assert.match(report, /line 152/u);
  assert.match(report, new RegExp(translate("de", "reportOmittedLogLines", { count: 2 }), "u"));

  get("change").onclick();
  assert.equal(get("log-omitted").hidden, true);
  assert.equal(get("log-omitted").textContent, "");
  const replacement = await selected(get, workers, "replacement.zip");
  for (let start = 0; start < 150; start += 15) {
    await replacement.onmessage({ data: { type: "progress", message: lines.slice(0, 15).map((_, index) => `replacement ${start + index + 1}`).join("\n") } });
  }
  assert.equal(get("log-omitted").hidden, true);
});

test("missing title metadata stays visible for both targets and follows the selected language", async t => {
  const { get, workers } = await setup(t, "missing-title-metadata-warning");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1, [{ key: "warnMetadataMissing" }]);
  const first = get("warning-list").children[0];
  assert.equal(first.textContent, translate("en", "warnMetadataMissing"));
  assert.equal(get("warnings").hidden, false);
  for (const target of ["linux", "windows"]) {
    document.querySelector = () => ({ value: target });
    get("target").listeners.get("change")();
    assert.equal(get("warning-list").children[0].textContent, translate("en", "warnMetadataMissing"));
  }
  selectLanguage(get, "de");
  assert.equal(get("warning-list").children[0].textContent, translate("de", "warnMetadataMissing"));
});

for (const [key, otherWarnings] of [
  ["warnIconMissing", false],
  ["warnIconMissing", true],
  ["warnSceSysMissing", false],
  ["warnSceSysMissing", true]
]) {
  test(key + " applies only to Windows" + (otherWarnings ? " alongside other warnings" : ""), async t => {
    const { get, workers } = await setup(t, "windows-icon-warning-" + key + "-" + otherWarnings);
    let target = "windows";
    document.querySelector = () => ({ value: target });
    const setTarget = value => {
      target = value;
      get("target").listeners.get("change")();
    };
    const acknowledge = () => {
      get("acknowledge").checked = true;
      get("acknowledge").listeners.get("change")();
    };
    const warnings = [{ key }];
    if (otherWarnings) warnings.push({ key: "warnModulesMissing" });
    const shownWarnings = () => get("warning-list").children.map(item => item.textContent);
    const translated = items => items.map(({ key }) => translate("en", key));

    get("file").files = [{ name: "app.zip" }];
    get("file").onchange();
    await inspect(workers[0], 1, warnings);
    assert.deepEqual(shownWarnings(), translated(warnings));
    assert.equal(get("convert").disabled, true);
    assert.equal(get("ready-note").textContent, translate("en", "readyWarnings"));

    setTarget("linux");
    assert.deepEqual(shownWarnings(), translated(warnings.slice(1)));
    assert.equal(get("warnings").hidden, !otherWarnings);
    assert.equal(get("convert").disabled, otherWarnings);
    assert.equal(get("ready-note").textContent === translate("en", "readyWarnings"), otherWarnings);
    if (otherWarnings) acknowledge();
    assert.match(get("ready-note").textContent, /v1-test/);
    assert.equal(get("convert").disabled, false);

    setTarget("windows");
    assert.deepEqual(shownWarnings(), translated(warnings));
    assert.equal(get("acknowledge").checked, false);
    assert.equal(get("convert").disabled, true);
    acknowledge();
    assert.equal(get("convert").disabled, false);

    setTarget("linux");
    assert.deepEqual(shownWarnings(), translated(warnings.slice(1)));
    assert.equal(get("convert").disabled, false);
  });
}

test("successful conversion retires inspection warnings and requires fresh acknowledgement", async t => {
  const { get, workers } = await setup(t, "completed-warning-reset");
  let target = "windows";
  document.querySelector = () => ({ value: target });
  const setTarget = value => {
    target = value;
    get("target").listeners.get("change")();
  };
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  let worker = workers[0];
  await inspect(worker, 1, [{ key: "warnIconMissing" }]);
  assert.equal(get("warnings").hidden, false);
  assert.equal(get("acknowledge").checked, false);
  assert.equal(get("convert").disabled, true);

  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await get("convert").onclick();
  await worker.onmessage({ data: {
    type: "complete", mode: "memory", blob: new Blob(["windows output"]),
    outputName: "main.elf", size: 14, release: "v1-test", apps: 1
  } });
  assert.equal(get("done").hidden, false);
  assert.equal(get("download").hidden, false);
  assert.equal(get("download").download, "app-windows.zip");

  setTarget("linux");
  selectLanguage(get, "de");
  assert.equal(get("warnings").hidden, true);
  assert.equal(get("warning-list").children.length, 0);
  assert.equal(get("acknowledge").checked, false);
  assert.equal(get("download").hidden, false);
  assert.equal(get("download").download, "app-windows.zip");

  get("change").onclick();
  setTarget("windows");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  worker = workers.at(-1);
  await inspect(worker, 1, [{ key: "warnIconMissing" }]);
  assert.equal(get("warnings").hidden, false);
  assert.equal(get("warning-list").children.length, 1);
  assert.equal(get("acknowledge").checked, false);
  assert.equal(get("convert").disabled, true);
});

test("inspection warnings follow the selected language without losing their app label", async t => {
  const { get, workers } = await setup(t, "locale-inspection-warnings");
  get("file").files = [{ name: "first.zip" }, { name: "second.zip" }];
  get("file").onchange();
  const worker = workers[0];
  const summary = { files: 1, totalBytes: 1024, modules: 0, selectedBytes: 1024, windowsSelectedBytes: 1024,
    warnings: [{ key: "warnSelfModuleSkipped", values: { names: "sce_module/example.prx" } }] };
  await worker.onmessage({ data: { type: "inspected", index: 0, summary } });
  await worker.onmessage({ data: { type: "inspected", index: 1, summary: { ...summary, warnings: [] } } });
  await worker.onmessage({ data: { type: "inspection-complete" } });
  const expected = locale => translate(locale, "warningPrefixed", { name: "first.zip",
    message: translate(locale, "warnSelfModuleSkipped", { names: "sce_module/example.prx" }) });
  assert.equal(get("warning-list").children[0].textContent, expected("en"));
  get("acknowledge").checked = true;
  selectLanguage(get, "de");
  assert.equal(get("warning-list").children[0].textContent, expected("de"));
  assert.equal(get("acknowledge").checked, true);
  await get("convert").onclick();
  await worker.onmessage({ data: { type: "complete", mode: "memory", outputName: "anyps5-apps", size: 5, release: "v1-test", apps: 2 } });
  assert.equal(get("done").hidden, false);
  assert.equal(get("warnings").hidden, true);
  assert.equal(get("warning-list").children.length, 0);
  assert.equal(get("acknowledge").checked, false);
  selectLanguage(get, "ar");
  assert.equal(get("warnings").hidden, true);
  assert.equal(get("warning-list").children.length, 0);
});

test("same-named batch archives use matching localized row numbers in warnings", async t => {
  const { get, workers } = await setup(t, "duplicate-archive-warning-labels");
  get("file").files = [{ name: "game.zip" }, { name: "game.zip" }];
  get("file").onchange();
  const worker = workers[0];
  const summary = index => ({ files: index + 1, totalBytes: (index + 1) * 1024, modules: 0,
    selectedBytes: 1024, windowsSelectedBytes: 1024,
    warnings: index === 1 ? [{ key: "warnModulesMissing" }] : [] });
  await worker.onmessage({ data: { type: "inspected", index: 0, summary: summary(0) } });
  await worker.onmessage({ data: { type: "inspected", index: 1, summary: summary(1) } });
  await worker.onmessage({ data: { type: "inspection-complete" } });

  const rowLabel = locale => translate(locale, "appRowLabel", { name: "game.zip", index: 2 });
  const warning = locale => translate(locale, "warningPrefixed", {
    name: rowLabel(locale), message: translate(locale, "warnModulesMissing")
  });
  assert.deepEqual(get("app-list").children.map(row => row.children[0].textContent), [
    translate("en", "appRowLabel", { name: "game.zip", index: 1 }), rowLabel("en")
  ]);
  assert.equal(get("warning-list").children[0].textContent, warning("en"));
  selectLanguage(get, "de");
  assert.deepEqual(get("app-list").children.map(row => row.children[0].textContent), [
    translate("de", "appRowLabel", { name: "game.zip", index: 1 }), rowLabel("de")
  ]);
  assert.equal(get("warning-list").children[0].textContent, warning("de"));
});

test("batch warning guidance follows language, save mode and acknowledgement", async t => {
  const { get, workers } = await setup(t, "batch-warning-guidance", { showDirectoryPicker: async () => ({}) });
  get("save").value = "disk";
  get("file").files = [{ name: "a.zip" }, { name: "b.zip" }];
  get("file").onchange();
  await inspect(workers[0], 2);
  const note = get("ready-note");
  assert.equal(note.textContent, translate("en", "readyFolderBlockedBatch"));
  get("save").value = "memory";
  get("save").listeners.get("change")();
  assert.equal(note.textContent, translate("en", "readyWarnings"));
  selectLanguage(get, "de");
  assert.equal(note.textContent, translate("de", "readyWarnings"));
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  assert.match(note.textContent, /v1-test/);
  assert.equal(get("convert").disabled, false);
});

test("changing input does not let its old release request end the new inspection", async t => {
  const old = deferred();
  const replacement = deferred();
  let calls = 0;
  const { get, workers } = await setup(t, "release-change-input", { fetch: async () => {
    calls++;
    if (calls === 1) return validReleaseResponse();
    return calls === 2 ? old.promise : replacement.promise;
  } });
  get("file").files = [{ name: "old.zip" }];
  get("file").onchange();
  await inspect(workers[0], 1);
  assert.equal(get("selection").hidden, false);
  get("change").onclick();
  assert.equal(get("drop").hidden, false);
  get("file").files = [{ name: "replacement.zip" }];
  get("file").onchange();
  const worker = workers[1];
  old.reject(new TypeError("temporary network failure for old inspection"));
  await setImmediate();
  assert.equal(worker.terminated, false, "old request ended the replacement inspection");
  assert.equal(get("error").hidden, true);
  assert.equal(calls, 3);
  replacement.resolve(validReleaseResponse());
  await inspect(worker, 1);
  get("acknowledge").checked = true;
  get("acknowledge").listeners.get("change")();
  await setImmediate();
  assert.equal(get("convert").disabled, false);
});

test("a new input error does not inherit logs, phase or filename from a previous job", async t => {
  const { get, workers } = await setup(t, "no-stale-failure-context");
  const first = await selected(get, workers, "secret-game.zip");
  await get("convert").onclick();
  await first.onmessage({ data: { type: "progress", stage: 1, appCount: 1, appIndex: 0, appName: "secret-game.zip", input: "eboot.bin" } });
  await first.onmessage({ data: { type: "progress", appName: "secret-game.zip", message: "private native log line" } });
  await first.onmessage({ data: { type: "error", message: "first failure" } });
  const firstReport = get("error").children[1].children[1].textContent;
  assert.match(firstReport, /private native log line/u);
  assert.match(firstReport, /secret-game\.zip · eboot\.bin/u);

  get("file").files = [{ name: "readme.txt" }];
  get("file").onchange();
  await setImmediate();
  const secondReport = get("error").children[1].children[1].textContent;
  assert.doesNotMatch(secondReport, /private native log line/u);
  assert.doesNotMatch(secondReport, /secret-game\.zip/u);
  assert.doesNotMatch(secondReport, /Phase:/u);
  assert.match(secondReport, /Input: readme\.txt/u);
});

test("changing input after completion clears previous logs before a later error", async t => {
  const { get, workers } = await setup(t, "change-clears-logs");
  const first = await selected(get, workers, "finished.zip");
  await get("convert").onclick();
  await first.onmessage({ data: { type: "progress", appName: "finished.zip", message: "completed log line" } });
  await first.onmessage({ data: { type: "complete", mode: "memory", blob: new Blob(["zip"]), outputName: "main.elf", size: 3, release: "v1-test", apps: 1 } });
  get("change").onclick();
  assert.equal(get("log").textContent, "");

  get("file").files = [{ name: "notes.txt" }];
  get("file").onchange();
  await setImmediate();
  const report = get("error").children[1].children[1].textContent;
  assert.doesNotMatch(report, /completed log line/u);
  assert.doesNotMatch(report, /finished\.zip/u);
  assert.match(report, /Input: notes\.txt/u);
});

test("patch preflight failure reports the patch filename without stale inspection phase", async t => {
  const { get, workers } = await setup(t, "patch-failure-context");
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  await workers[0].onmessage({ data: { type: "progress", phaseKey: "inspectingFiles", appName: "app.zip", input: "sce_module/lib.prx", completed: 1, total: 1 } });
  await inspect(workers[0], 1, []);
  get("patch").files = [new File([new Uint8Array([0xff, 0xfe])], "broken.toml")];
  await get("patch").onchange();
  await get("convert").onclick();
  const report = get("error").children[1].children[1].textContent;
  assert.match(report, /Input: broken\.toml/u);
  assert.doesNotMatch(report, /sce_module\/lib\.prx/u);
  assert.doesNotMatch(report, /Phase:/u);
});

test("worker messageerror fails cleanly and restores selection", async t => {
  const { get, workers } = await setup(t, "worker-messageerror");
  const current = await selected(get, workers, "app.zip");
  await get("convert").onclick();
  await current.onmessageerror();
  assert.equal(current.terminated, true);
  assert.equal(get("error").hidden, false);
  assert.equal(get("error").children[0].textContent, translate("en", "workerStopped"));
  assert.equal(get("drop").hidden, false);
  assert.equal(get("cancel").hidden, true);
  assert.equal(get("choose").disabled, false);

  const replacement = await selected(get, workers, "next.zip");
  assert.equal(replacement.terminated, false);
  assert.equal(get("archive-name").textContent, "next.zip");
});

test("cleanup failures in an expanded report follow repeated language changes", async t => {
  const parent = {
    async getDirectoryHandle(name, options) {
      if (!options?.create) throw new DOMException("Folder not found", "NotFoundError");
      return {
        async getFileHandle() {
          return { async createWritable() { return { async abort() { throw new Error("file busy"); } }; } };
        }
      };
    },
    async removeEntry() { throw new Error("folder busy"); }
  };
  const { get, workers } = await setup(t, "locale-cleanup-failures", { showDirectoryPicker: async () => parent });
  const worker = await selected(get, workers, "app.zip");
  get("save").value = "disk";
  get("save").listeners.get("change")();
  await get("convert").onclick();
  await worker.onmessage({ data: { type: "open-file", name: "eboot.elf" } });
  await worker.onerror({ message: "conversion failed" });

  const error = get("error");
  const details = error.children[1];
  details.open = true;
  const text = details.children[1];
  for (const locale of ["de", "fr", "en"]) {
    selectLanguage(get, locale);
    const fileWarning = translate(locale, "discardFileFailed", { message: "file busy" });
    const folderWarning = translate(locale, "discardFolderFailed", { name: "app-linux", message: "folder busy" });
    assert.equal(error.children[0].textContent, ["conversion failed", fileWarning, folderWarning].join("\n"));
    assert.ok(text.textContent.includes(fileWarning));
    assert.ok(text.textContent.includes(folderWarning));
    assert.equal(details.open, true);
  }
});

test("beforeunload warns only while inspection, conversion or cleanup is active", async t => {
  const windowListeners = new Map();
  const cleanup = deferred();
  const { get, workers } = await setup(t, "beforeunload-guard", {
    addEventListener(type, listener) { windowListeners.set(type, listener); },
    showSaveFilePicker: async () => ({ async createWritable() { return { abort: () => cleanup.promise }; } })
  });
  const beforeunload = windowListeners.get("beforeunload");
  assert.equal(typeof beforeunload, "function");
  const trigger = () => {
    let prevented = false;
    beforeunload({ preventDefault() { prevented = true; } });
    return prevented;
  };

  assert.equal(trigger(), false);
  get("file").files = [{ name: "app.zip" }];
  get("file").onchange();
  assert.equal(trigger(), true);
  await inspect(workers[0], 1, []);
  assert.equal(trigger(), false);

  await get("convert").onclick();
  assert.equal(trigger(), true);
  const cancelling = get("cancel").onclick();
  await setImmediate();
  assert.equal(trigger(), true);
  cleanup.resolve();
  await cancelling;
  assert.equal(trigger(), false);
});
