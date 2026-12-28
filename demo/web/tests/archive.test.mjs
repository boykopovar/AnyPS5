import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { pathToFileURL } from "node:url";
import path from "node:path";
import { register } from "node:module";

register("./cdn-loader.mjs", import.meta.url, { data: { url: process.env.ANYPS5_TEST_ZIP_URL, path: process.env.ANYPS5_TEST_ZIP_PATH } });

const site = name => pathToFileURL(path.join(process.argv[2], name)).href;
const { Archive, batchMemoryEstimate, memoryEstimate, MEMORY_LIMIT, CONVERSION_LIMIT, ICON_LIMIT, packageArchive } = await import(site("archive.mjs"));
const { BlobReader, BlobWriter, Uint8ArrayReader, Uint8ArrayWriter, ZipReader, ZipWriter } = await import(process.env.ANYPS5_TEST_ZIP_URL);
await import("./archive-reserved.test.mjs");
const { default: createRelinker } = await import(site("native/relinker_wasm.mjs"));
const native = await createRelinker();
const executable = new Uint8Array(await readFile(path.join(process.argv[3], "main.elf")));
const module = new Uint8Array(await readFile(path.join(process.argv[3], "module.elf")));
const plainExecutable = new Uint8Array(await readFile(path.join(process.argv[3], "unwrapped.elf")));
const plainModule = new Uint8Array(await readFile(path.join(process.argv[3], "unwrapped.prx")));
const wrappedExecutable = new Uint8Array(await readFile(path.join(process.argv[3], "eboot.bin")));
const wrappedModule = new Uint8Array(await readFile(path.join(process.argv[3], "module.self")));
const resource = new Uint8Array(2 * 1024 * 1024).fill(65);
const originalReceipt = new TextEncoder().encode('{"original":true}');

for (const directory of ["sce_modules/", "prx/", "Media/Modules/", "Media/Plugins/", ""]) {
  const archive = new Archive([{path: "app/main.elf", file: new Blob([executable])},
                               {path: `app/${directory}library.prx`, file: new Blob([module])}]);
  try {
    await archive.inspect(() => {});
    for (const target of ["linux", "windows"]) {
      const input = await archive.conversionInput(target, false, () => {});
      const output = native.Convert(input, () => {});
      assert.equal(output.ok, true, output.error);
      assert.deepEqual(output.modules.map(item => item.name), [`app0/${directory}library.prx.guest.prx`]);
      if (directory.startsWith("Media/") || !directory) {
        const archives = [];
        const libraries = await zip([["libs/provider.prx", new Uint8Array([1])]]);
        await packageArchive(archive, output, input.outputName, libraries, new WritableStream({ write(chunk) { archives.push(chunk.slice()); } }), () => {});
        const reader = new ZipReader(new BlobReader(new Blob(archives)));
        try {
          const entries = new Map((await reader.getEntries()).map(entry => [entry.filename, entry]));
          const original = await entries.get(`app0/${directory}library.prx`).getData(new Uint8ArrayWriter());
          const converted = await entries.get(output.modules[0].name).getData(new Uint8ArrayWriter());
          assert.deepEqual(original, module);
          assert.deepEqual(converted, output.modules[0].bytes);
          if (target === "windows") assert(Buffer.from(converted).includes(Buffer.from("__aps5_guest_initialize\0")));
        } finally { await reader.close(); }
      }
    }
  } finally { await archive.close(); }
}

async function zip(entries) {
  const output = new BlobWriter("application/zip");
  const writer = new ZipWriter(output, { zip64: true, level: 9, useWebWorkers: false, useCompressionStream: false });
  for (const [name, bytes, options] of entries) await writer.add(name, bytes ? new Uint8ArrayReader(bytes) : undefined, options);
  return writer.close();
}

assert.equal(CONVERSION_LIMIT, 512 * 1024 * 1024);
for (const target of ["windows", "linux"]) {
  const reference = native.Convert({ name: "eboot.bin", outputName: target === "windows" ? "eboot.exe" : "eboot.elf",
    target, toIntel: false, executable: plainExecutable, modules: [{ name: "sce_module/library.prx", bytes: plainModule }], icon: null }, () => {});
  assert.equal(reference.ok, true, reference.error);
  for (const [main, library] of [[wrappedExecutable, wrappedModule], [plainExecutable, wrappedModule], [wrappedExecutable, plainModule]]) {
    const entries = [["app/eboot.bin", main], ["app/sce_module/library.prx", library]];
    for (const files of [await zip(entries), entries.map(([path, bytes]) => ({ path, file: new Blob([bytes]) }))]) {
      const archive = new Archive(files);
      try {
        const summary = await archive.inspect(() => {});
        assert.equal(summary.pendingSelf, true);
        assert.equal(summary.modules, library === wrappedModule ? 0 : 1);
        assert.equal(summary.selectedBytes, main.length + (library === wrappedModule ? 0 : library.length));
        const input = await archive.conversionInput(target, false, () => {});
        assert.equal(input.selectedBytes, Math.max(main.length + library.length, plainExecutable.length + plainModule.length));
        const result = native.Convert(input, () => {});
        assert.equal(result.ok, true, result.error);
        assert.deepEqual(result.executable, reference.executable);
        assert.deepEqual(result.modules, reference.modules);
      } finally { await archive.close(); }
    }
  }
}

const both = new Archive(await zip([["app/eboot.bin", wrappedExecutable], ["app/eboot.elf", executable]]));
try {
  assert.equal((await both.inspect(() => {})).name, "eboot.elf");
} finally { await both.close(); }

const unsupported = new Uint8Array(0x400);
unsupported.set(wrappedModule.subarray(0, 4));
const emptyBlock = new Blob([new Uint8Array(1024 * 1024)]);
const oversizedSelf = new Blob([unsupported, ...Array(512).fill(emptyBlock)]);
const optionalArchive = new Archive([
  { path: "app/eboot.elf", file: new Blob([executable]) },
  { path: "app/prx/extra.prx", file: oversizedSelf }
]);
try {
  assert.equal((await optionalArchive.inspect(() => {})).pendingModules, true);
  const reports = [];
  const input = await optionalArchive.conversionInput("linux", false, event => reports.push(event));
  assert.deepEqual(input.unavailableModules, ["extra.prx"]);
  assert.equal(input.selectedBytes, executable.length);
  assert.equal(input.modules.length, 0);
  assert(reports.some(event => event.message?.includes("extra.prx")));
  const result = native.Convert(input, () => {});
  assert.equal(result.ok, true, result.error);
} finally { await optionalArchive.close(); }

const invalidMain = new Archive(await zip([["eboot.bin", unsupported]]));
try {
  assert.equal((await invalidMain.inspect(() => {})).pendingSelf, true);
  await assert.rejects(invalidMain.conversionInput("linux", false, () => {}), /inner ELF/u);
}
finally { await invalidMain.close(); }

const aligned = wrappedModule.slice();
const view = new DataView(aligned.buffer);
view.setUint16(0x180 + 56, 1, true);
view.setUint32(0x1c0, 1, true);
for (const [offset, value] of [[8, 0x400], [16, 0], [32, 16], [40, 16], [48, 64 << 20]]) {
  view.setBigUint64(0x1c0 + offset, BigInt(value), true);
}
const padded = new Archive(await zip([["eboot.bin", aligned]]));
try {
  const summary = await padded.inspect(() => {});
  assert.equal(summary.selectedBytes, aligned.length);
  const input = await padded.conversionInput("linux", false, () => {});
  assert.equal(input.selectedBytes, (64 << 20) + 16);
  assert(batchMemoryEstimate([{ ...summary, selectedBytes: input.selectedBytes }], "linux", 0) > MEMORY_LIMIT);
} finally { await padded.close(); }

const icon = new Uint8Array(256);
const requiredModule = ["app/prx/required.prx", module];
const last = aligned.slice();
const lastSize = (64 << 20) - 7 * 16 - executable.length - module.length;
new DataView(last.buffer).setBigUint64(0x1c0 + 16, BigInt(lastSize - 16), true);
const candidates = Array.from({ length: 8 }, (_, i) => ["app/prx/optional" + i + ".prx", i === 7 ? last : aligned]);
for (const entries of [[requiredModule, ...candidates], [...candidates, requiredModule]]) {
  const archive = new Archive(await zip([["app/eboot.elf", executable], ...entries, ["app/sce_sys/icon0.png", icon]]));
  try {
    await archive.inspect(() => {});
    const linux = await archive.conversionInput("linux", false, () => {});
    assert.equal(linux.selectedBytes, CONVERSION_LIMIT);
    assert.deepEqual(linux.unavailableModules, []);
    const windows = await archive.conversionInput("windows", false, () => {});
    assert.deepEqual(windows.unavailableModules, ["optional7.prx"]);
    assert.deepEqual(windows.modules.find(item => item.name === "prx/required.prx").bytes, module);
    assert.deepEqual(windows.icon, icon);
    assert.equal(windows.selectedBytes, CONVERSION_LIMIT - lastSize + icon.length);
  } finally { await archive.close(); }
}

const rawLimit = new Archive([
  { path: "app/eboot.elf", file: new Blob([executable]) },
  { path: "app/prx/large.prx", file: oversizedSelf.slice(0, CONVERSION_LIMIT - executable.length - module.length + 1) },
  { path: requiredModule[0], file: new Blob([module]) }
]);
try {
  await rawLimit.inspect(() => {});
  const input = await rawLimit.conversionInput("linux", false, () => {});
  assert.deepEqual(input.unavailableModules, ["large.prx"]);
  assert.deepEqual(input.modules.map(item => item.name), ["prx/required.prx"]);
} finally { await rawLimit.close(); }

const source = await zip([["title/", null, { directory: true }], ["title/program.dat", executable], ["title/sce_module/library.prx.esbak", module], ["title/sce_module/library.prx", unsupported], ["title/sce_module/library.prx.esbak.guest.prx", new Uint8Array([77, 90, 0, 0])], ["title/sce_sys/param.json", new TextEncoder().encode("{}")], ["title/sce_module/assets/helper.elf", executable], ["title/shaders/example.frag", executable], ["title/content/resource.bin", resource]]);
const folder = [
  { path: "title/program.dat", file: new Blob([executable]) },
  { path: "title/sce_module/library.prx.esbak", file: new Blob([module]) },
  { path: "title/sce_module/library.prx", file: new Blob([unsupported]) },
  { path: "title/sce_module/library.prx.esbak.guest.prx", file: new Blob([new Uint8Array([77, 90, 0, 0])]) },
  { path: "title/sce_sys/param.json", file: new Blob(["{}"]) },
  { path: "title/sce_module/assets/helper.elf", file: new Blob([executable]) },
  { path: "title/shaders/example.frag", file: new Blob([executable]) },
  { path: "title/content/resource.bin", file: new Blob([resource]) },
  { path: "title/anyps5-conversion.json", file: new Blob([originalReceipt]) }
];
const dosDirectoryOptions = { versionMadeBy: 20, externalFileAttributes: 0x10 };
const dosEntries = await Promise.all(folder.map(async ({ path, file }) => [path, new Uint8Array(await file.arrayBuffer())]));
const dosSource = await zip([["title", new Uint8Array(), dosDirectoryOptions], ...dosEntries]);
const dosReader = new ZipReader(new BlobReader(dosSource));
const [dosRoot] = await dosReader.getEntries();
assert.equal(dosRoot.filename, "title");
assert.equal(dosRoot.directory, true);
await dosReader.close();
const duplicateDosDirectory = new Archive(await zip([
  ["title", new Uint8Array(), dosDirectoryOptions], ["title/", null, { directory: true }], ["title/program.dat", executable]
]));
try { await assert.rejects(duplicateDosDirectory.inspect(() => {}), /Duplicate ZIP path/u); }
finally { await duplicateDosDirectory.close(); }

for (const [kind, selected] of [["ZIP", source], ["DOS-directory ZIP", dosSource], ["folder", folder]]) {
for (const target of ["windows", "linux"]) {
  const archive = new Archive(selected);
  const summary = await archive.inspect(() => {});
  assert.equal(summary.name, "program.dat");
  assert.equal(summary.pendingSelf, true);
  assert.equal(summary.root, "title/");
  assert.equal(summary.modules, 1);
  assert.equal(summary.selectedBytes, executable.length + module.length);
  const reports = [];
  const input = await archive.conversionInput(target, false, event => reports.push(event));
  assert(reports.some(event => event.message?.includes("sce_module/library.prx")));
  assert.equal(input.selectedBytes, executable.length + module.length);
  assert.equal(input.modules.length, 1);
  assert.deepEqual(input.executable, executable);
  assert.equal(input.modules[0].name, "sce_module/library.prx.esbak");
  const events = [];
  const converted = native.Convert(input, event => events.push(event));
  assert.equal(converted.ok, true, converted.error);
  assert.equal(converted.executable[0], target === "windows" ? 77 : 127);
  if (kind === "ZIP") {
    const readPatch = name => readFile(path.join(process.argv[3], name), "utf8");
    const patch = await readPatch("valid.toml");
    const patched = native.Convert({ ...input, patch }, () => {});
    assert.equal(patched.ok, true, patched.error);
    assert.notDeepEqual(patched.executable, converted.executable);
    const modulePatch = await readPatch("module.toml");
    const patchedModule = native.Convert({ ...input, patch: modulePatch }, () => {});
    assert.equal(patchedModule.ok, true, patchedModule.error);
    assert.equal(patchedModule.modules.length, 1);
    assert.notDeepEqual(patchedModule.modules[0].bytes, converted.modules[0].bytes);
    const mismatch = await readPatch("mismatch.toml");
    for (const [badPatch, message] of [
      [mismatch, /expected [0-9a-f]+ found [0-9a-f]+/iu],
      [patch.replace("program.dat", "other.elf"), /unmatched patch target/iu],
      ["format = 1", /no patch entries/iu],
      ["format = 2", /unsupported format/iu]
    ]) {
      const rejected = native.Convert({ ...input, patch: badPatch }, () => {});
      assert.equal(rejected.ok, false);
      assert.match(rejected.error, message);
      assert.equal(rejected.executable, undefined);
      assert.equal(rejected.modules, undefined);
    }
    assert.deepEqual(input.executable, executable);
  }
  if (target === "windows") {
    const image = new DataView(converted.executable.buffer, converted.executable.byteOffset, converted.executable.byteLength);
    assert.equal(image.getUint16(image.getUint32(60, true) + 24 + 68, true), 3);
  }
  assert(events.some(event => event.stage === 6 && event.completed > 0));
  const libraries = await zip([["libs/system.prx", new Uint8Array([1, 2, 3])]]);
  const chunks = [];
  let maxChunk = 0;
  const destination = new WritableStream({ async write(chunk) {
    maxChunk = Math.max(maxChunk, chunk.length);
    chunks.push(chunk.slice());
    await new Promise(resolve => setTimeout(resolve, 1));
  } });
  const receipt = { version: 1, release: { tag: "v1-test", revision: "0123456789abcdef0123456789abcdef01234567" }, target, toIntel: false };
  await packageArchive(archive, converted, input.outputName, libraries, destination, () => {}, false, { receipt });
  await destination.close();
  const reader = new ZipReader(new BlobReader(new Blob(chunks)));
  const entries = await reader.getEntries();
  const byName = new Map(entries.map(entry => [entry.filename, entry]));
  assert(byName.has(input.outputName));
  assert(byName.has("libs/system.prx"));
  const receiptBytes = await byName.get("anyps5-conversion.json").getData(new Uint8ArrayWriter(), { checkSignature: true });
  assert.deepEqual(JSON.parse(new TextDecoder().decode(receiptBytes)), receipt);
  if (kind !== "ZIP") {
    assert.deepEqual(await byName.get("app0/anyps5-conversion.json").getData(new Uint8ArrayWriter(), { checkSignature: true }), originalReceipt);
  }
  assert.deepEqual(await byName.get("app0/shaders/example.frag").getData(new Uint8ArrayWriter(), { checkSignature: true }), executable);
  assert.deepEqual(await byName.get("app0/sce_module/library.prx.esbak.guest.prx").getData(new Uint8ArrayWriter(), { checkSignature: true }), converted.modules[0].bytes);
  assert.deepEqual(await byName.get("app0/sce_module/library.prx").getData(new Uint8ArrayWriter(), { checkSignature: true }), unsupported);
  assert.deepEqual(await byName.get("app0/program.dat").getData(new Uint8ArrayWriter(), { checkSignature: true }), executable);
  assert.deepEqual(await byName.get("app0/sce_module/assets/helper.elf").getData(new Uint8ArrayWriter(), { checkSignature: true }), executable);
  assert.deepEqual(await byName.get("app0/content/resource.bin").getData(new Uint8ArrayWriter(), { checkSignature: true }), resource);
  assert.equal((byName.get(input.outputName).externalFileAttributes >>> 16) & 0o777, 0o755);
  assert(maxChunk < resource.length);
  const saved = new Map();
  let active = false;
  let directoryChunk = 0;
  await packageArchive(archive, converted, input.outputName, libraries, {
    async directory(name) { saved.set(name, null); },
    async file(name) {
      assert.equal(active, false);
      active = true;
      const pieces = [];
      return new WritableStream({
        async write(chunk) {
          directoryChunk = Math.max(directoryChunk, chunk.length);
          pieces.push(chunk.slice());
          await new Promise(resolve => setTimeout(resolve, 1));
        },
        async close() {
          saved.set(name, new Uint8Array(await new Blob(pieces).arrayBuffer()));
          active = false;
        }
      });
    }
  }, () => {}, true, { receipt });
  assert.equal(active, false);
  assert(directoryChunk < resource.length);
  assert.equal(saved.size, entries.length);
  for (const entry of entries) {
    assert(saved.has(entry.filename));
    if (!entry.directory) assert.deepEqual(saved.get(entry.filename), await entry.getData(new Uint8ArrayWriter(), { checkSignature: true }));
  }
  await reader.close();
  await archive.close();
  console.log(`${kind}, ${target}: conversion, original files, modules, permissions, streamed ZIP and directory output verified`);
}
}

const bundleArchive = new Archive(source);
await bundleArchive.inspect(() => {});
const bundleInput = await bundleArchive.conversionInput("linux", false, () => {});
const bundleConversion = native.Convert(bundleInput, () => {});
assert.equal(bundleConversion.ok, true, bundleConversion.error);
const bundleLibraries = await zip([["libs/system.prx", new Uint8Array([1, 2, 3])]]);
const bundleWriter = new ZipWriter(new BlobWriter("application/zip"), { zip64: true, level: 9, useWebWorkers: false, useCompressionStream: false });
const bundleReceipt = { version: 1, release: { tag: "v1-test", revision: "0123456789abcdef0123456789abcdef01234567" }, target: "linux", toIntel: false };
await packageArchive(bundleArchive, bundleConversion, bundleInput.outputName, bundleLibraries, null, () => {}, false, { prefix: "01-first/", writer: bundleWriter, receipt: bundleReceipt });
await packageArchive(bundleArchive, bundleConversion, bundleInput.outputName, bundleLibraries, null, () => {}, false, { prefix: "02-second/", writer: bundleWriter, receipt: bundleReceipt });
const bundle = await bundleWriter.close();
const bundleReader = new ZipReader(new BlobReader(bundle));
const bundleEntries = await bundleReader.getEntries();
const bundleNames = new Set(bundleEntries.map(entry => entry.filename));
assert(bundleNames.has(`01-first/${bundleInput.outputName}`));
assert(bundleNames.has("01-first/libs/system.prx"));
assert(bundleNames.has("01-first/app0/content/resource.bin"));
assert(bundleNames.has(`02-second/${bundleInput.outputName}`));
assert(bundleNames.has("02-second/libs/system.prx"));
assert(bundleNames.has("02-second/app0/content/resource.bin"));
assert(!bundleNames.has("anyps5-conversion.json"));
for (const directory of ["01-first", "02-second"]) {
  const entry = bundleEntries.find(item => item.filename === directory + "/anyps5-conversion.json");
  const bytes = await entry.getData(new Uint8ArrayWriter(), { checkSignature: true });
  assert.deepEqual(JSON.parse(new TextDecoder().decode(bytes)), bundleReceipt);
}
await bundleReader.close();
await bundleArchive.close();
console.log("Multiple app packages append under separate roots in a single ZIP");

for (const [entries, error] of [
  [[["one", executable], ["two", executable]], /exactly one/u],
  [[["readme", new Uint8Array([1])]], /doesn't look like a PS5 app/u],
  [[["eboot.bin", new Uint8Array([79, 21, 61, 29])]], /SELF container/u],
  [[["eboot.bin", new Uint8Array([84, 20, 245, 238])]], /SELF container/u],
  [[["app", executable], ["..\/escape", resource]], /Unsafe ZIP/u],
  [[["app", executable], ["APP", resource]], /Duplicate ZIP/u],
  [[["app", executable], ["folder", resource], ["folder/file", resource]], /also used as a folder/u],
  [[["app", executable], ["link", resource, { versionMadeBy: 0x31e, externalFileAttributes: (0o120777 << 16) >>> 0 }]], /Links and special/u]
]) {
  const archive = new Archive(await zip(entries));
  await assert.rejects(archive.inspect(() => {}), error);
  await archive.close();
}
const missing = new Archive(await zip([["any-name", executable]]));
assert.equal((await missing.inspect(() => {})).warnings.length, 3);
await missing.close();
for (const [label, metadataEntries, missingMetadata] of [
  ["neither file", [], true],
  ["param.json", [["title/sce_sys/param.json", originalReceipt]], false],
  ["param.sfo", [["title/sce_sys/param.sfo", originalReceipt]], false],
  ["both files", [["title/sce_sys/param.json", originalReceipt], ["title/sce_sys/param.sfo", originalReceipt]], false],
  ["directory", [["title/sce_sys/param.json/", null, { directory: true }]], true],
  ["nested file", [["title/sce_sys/nested/param.json", originalReceipt]], true]
]) {
  const archive = new Archive(await zip([
    ["title/eboot.bin", executable],
    ["title/sce_module/library.prx", module],
    ...metadataEntries
  ]));
  const summary = await archive.inspect(() => {});
  assert.equal(summary.warnings.some(warning => warning.key === "warnMetadataMissing"), missingMetadata, label);
  assert(summary.warnings.some(warning => warning.key === "warnIconMissing"), label);
  await archive.close();
}
const selfModule = new Archive(await zip([["program.dat", executable],["sce_module/library.prx", new Uint8Array([84, 20, 245, 238])]]));
const selfModuleSummary = await selfModule.inspect(() => {});
assert.equal(selfModuleSummary.warnings.length, 2);
assert(selfModuleSummary.warnings.some(warning => warning.key === "warnSelfModuleSkipped"));
await selfModule.close();
assert(memoryEstimate(200 * 1024 ** 3, 1024, 1024, 100) > MEMORY_LIMIT);
const invalid = native.Convert({ target: "unsupported" }, () => {});
assert.equal(invalid.ok, false);
console.log("Archive validation, missing-folder warnings and large-download budget verified");

const iconBytes = new Uint8Array(1024 * 1024);
const iconArchive = new Archive([
  { path: "title/program.elf", file: new Blob([new Uint8Array([0x7f, 69, 76, 70])]) },
  { path: "title/sce_sys/icon0.png", file: new Blob([iconBytes]) }
]);
const iconSummary = await iconArchive.inspect(() => {});
assert.equal(iconSummary.selectedBytes, 4);
assert.equal(iconSummary.windowsSelectedBytes, iconBytes.length + 4);
assert.equal((await iconArchive.conversionInput("linux", false, () => {})).icon, null);
assert.equal((await iconArchive.conversionInput("windows", false, () => {})).icon.length, iconBytes.length);
const librariesAtBudgetEdge = MEMORY_LIMIT
  - memoryEstimate(iconSummary.totalBytes, iconSummary.selectedBytes, 0, iconSummary.files)
  - iconBytes.length * 2;
assert(memoryEstimate(iconSummary.totalBytes, iconSummary.selectedBytes, librariesAtBudgetEdge, iconSummary.files) < MEMORY_LIMIT);
assert(memoryEstimate(iconSummary.totalBytes, iconSummary.windowsSelectedBytes, librariesAtBudgetEdge, iconSummary.files) > MEMORY_LIMIT);
await iconArchive.close();
console.log("Linux conversion input and memory estimate exclude the Windows-only icon");

const oversizedIconArchive = new Archive([
  { path: "title/program.elf", file: new Blob([new Uint8Array([0x7f, 69, 76, 70])]) },
  { path: "title/sce_sys/icon0.png", file: new Blob([new Uint8Array(ICON_LIMIT + 1)]) }
]);
const oversizedIconSummary = await oversizedIconArchive.inspect(() => {});
assert.equal(oversizedIconSummary.windowsIconTooLarge, true);
assert.equal(oversizedIconArchive.selectedBytesForTarget("linux"), 4);
assert.throws(() => oversizedIconArchive.selectedBytesForTarget("windows"), /16 MiB/u);
assert.equal((await oversizedIconArchive.conversionInput("linux", false, () => {})).icon, null);
await oversizedIconArchive.close();
console.log("Oversized Windows-only icons do not block Linux conversion");

const workerMessages = [];
globalThis.self = { postMessage: message => workerMessages.push(message) };
const worker = await import(site("worker.mjs"));
const appMetadata = new TextEncoder().encode("{}");
const wrappedApp = await zip([
  ["prx/program.dat", executable],
  ["prx/sce_sys/param.json", appMetadata],
  ["prx/sce_module/runtime.prx", module],
  ["prx/content/resource.bin", resource]
]);
const unwrappedApp = await zip([["program.dat", executable], ["prx/runtime.prx", module]]);
for (const entries of [
  [["prx/runtime.prx", module]],
  [["prx/readme.txt", appMetadata], ["prx/sce_sys/param.json", appMetadata], ["prx/sce_module/runtime.prx", module]],
  [["prx/first.elf", executable], ["prx/second.elf", executable], ["prx/sce_sys/param.json", appMetadata]]
]) {
  const file = await zip(entries);
  await self.onmessage({ data: { type: "inspect", inputs: [{ name: "no-app-root.zip", file }] } });
  assert.match(workerMessages.find(message => message.type === "error")?.message, /doesn't look like a PS5 app/u);
  assert.equal(workerMessages.some(message => message.type === "inspection-complete"), false);
  workerMessages.length = 0;
}
for (const [files, roots] of [[[unwrappedApp], [""]], [[wrappedApp], ["prx/"]], [[source, wrappedApp], ["title/", "prx/"]]]) {
  const inputs = files.map((file, index) => ({ name: "app-" + index + ".zip", file }));
  await self.onmessage({ data: { type: "inspect", inputs } });
  assert.equal(workerMessages.find(message => message.type === "error")?.message, undefined);
  assert.deepEqual(workerMessages.filter(message => message.type === "inspected").map(message => [message.summary.root, message.summary.modules]),
    roots.map(root => [root, 1]));
  assert(workerMessages.some(message => message.type === "inspection-complete" && message.count === inputs.length));
  workerMessages.length = 0;
}
const libraryArchive = await zip([["libs/system.prx", new Uint8Array([1, 2, 3])]]);
const libraryBytes = new Uint8Array(await libraryArchive.arrayBuffer());
const librarySha256 = [...new Uint8Array(await crypto.subtle.digest("SHA-256", libraryBytes))]
  .map(byte => byte.toString(16).padStart(2, "0"))
  .join("");
const libraryPath = `libraries/windows-${librarySha256}.zip`;
const release = {
  tag: "v1",
  platforms: {
    windows: {
      path: libraryPath,
      size: libraryBytes.byteLength,
      expandedBytes: 3,
      sha256: librarySha256
    }
  }
};
const originalFetch = globalThis.fetch;
let latestResponse = new Response(null, { status: 403, headers: { "X-RateLimit-Remaining": "0" } });
globalThis.fetch = async url => {
  if (url === "./release.json") return new Response(JSON.stringify(release));
  if (url === "https://api.github.com/repos/boykopovar/AnyPS5/releases/latest") return latestResponse;
  if (url === libraryPath) return new Response(libraryBytes);
  throw new Error(`Unexpected fetch: ${url}`);
};
try {
  await self.onmessage({ data: { type: "inspect", file: await zip([["eboot.bin", aligned]]) } });
  assert(workerMessages.some(message => message.type === "inspection-complete"));
  await self.onmessage({ data: { type: "convert", target: "windows", mode: "memory" } });
  assert.match(workerMessages.find(message => message.type === "error")?.message, /memory-download budget/u);
  workerMessages.length = 0;
  latestResponse = new Response(null, { status: 403, headers: { "X-RateLimit-Remaining": "0" } });
  const downloaded = await worker.downloadLibraries("windows");
  assert.equal(downloaded.release.tag, release.tag);
  assert.deepEqual(new Uint8Array(await downloaded.file.arrayBuffer()), libraryBytes);
  assert(workerMessages.some(message => message.type === "progress" && /rate limit reached/u.test(message.message ?? "")));

  latestResponse = new Response(null, { status: 429 });
  const rateLimitedDownload = await worker.downloadLibraries("windows");
  assert.deepEqual(new Uint8Array(await rateLimitedDownload.file.arrayBuffer()), libraryBytes);

  latestResponse = new Response(null, { status: 403 });
  await assert.rejects(worker.downloadLibraries("windows"), /Cannot verify the latest release \(403\)/u);
  latestResponse = new Response(JSON.stringify({ tag_name: "v2" }));
  await assert.rejects(worker.downloadLibraries("windows"), /A new release is being published/u);

  latestResponse = new Response(null, { status: 429 });
  await self.onmessage({ data: { type: "inspect", inputs: [
    { name: "First App.zip", file: source },
    { name: "First App.zip", file: wrappedApp }
  ] } });
  assert.equal(workerMessages.filter(message => message.type === "inspected").length, 2);
  assert(workerMessages.some(message => message.type === "inspection-complete" && message.count === 2));
  await self.onmessage({ data: { type: "convert", target: "windows", toIntel: false, mode: "memory" } });
  const batchComplete = workerMessages.find(message => message.type === "complete");
  assert(batchComplete, workerMessages.find(message => message.type === "error")?.message);
  assert.equal(batchComplete.apps, 2);
  const batchReader = new ZipReader(new BlobReader(batchComplete.blob));
  const batchNames = new Set((await batchReader.getEntries()).map(entry => entry.filename));
  assert(batchNames.has("01-First-App/program.exe"));
  assert(batchNames.has("01-First-App/libs/system.prx"));
  assert(batchNames.has("01-First-App/app0/content/resource.bin"));
  assert(batchNames.has("02-First-App/program.exe"));
  assert(batchNames.has("02-First-App/libs/system.prx"));
  assert(batchNames.has("02-First-App/app0/content/resource.bin"));
  await batchReader.close();
  workerMessages.length = 0;
} finally {
  globalThis.fetch = originalFetch;
  workerMessages.length = 0;
}
await self.onmessage({ data: { type: "convert", target: "windows", mode: "disk" } });
assert.equal(workerMessages.length, 1);
assert.equal(workerMessages[0].type, "error");
assert.match(workerMessages[0].message, /browsers block DLL creation/u);
workerMessages.length = 0;
await self.onmessage({ data: { type: "inspect", inputs: [
  { name: "valid.zip", file: source },
  { name: "invalid.zip", file: new Blob(["not a ZIP"]) }
] } });
assert.equal(workerMessages.at(-1).type, "error");
assert.match(workerMessages.at(-1).message, /invalid\.zip/u);
assert.equal(workerMessages.some(message => message.type === "inspection-complete"), false);
delete globalThis.self;
console.log("Rate-limited release checks use the verified site manifest; other release-check failures remain errors");
console.log("Windows folder output rejected before conversion or file writes");
console.log("Multiple ZIP inputs stream into separate app roots; invalid inputs name the failing archive");

const sizedLibraries = await zip([["libs/system.prx", new Uint8Array([1, 2, 3])]]);
for (const expected of [2, 4]) {
  let writes = 0;
  await assert.rejects(packageArchive({ files: [] }, { executable: new Uint8Array([7]), modules: [] }, "program.elf",
    sizedLibraries, { async file() { writes++; return new WritableStream(); } }, () => {}, true,
    { expandedLibraryBytes: expected }), /expanded library size/u);
  assert.equal(writes, 0);
}
for (const prefix of [undefined, "01-first/"]) {
  const written = [];
  await packageArchive({ files: [] }, { executable: new Uint8Array([7]), modules: [] }, "program.elf",
    sizedLibraries, {
      async directory(name) { written.push(name); },
      async file(name) { written.push(name); return new WritableStream(); }
    }, () => {}, true, { ...(prefix ? { prefix } : {}), expandedLibraryBytes: 3 });
  assert(written.includes(`${prefix ?? ""}program.elf`));
  assert(written.includes(`${prefix ?? ""}libs/system.prx`));
}

for (const compression of [12, 14]) {
  const stored = await zip([["libs/system.prx", new Uint8Array([1, 2, 3]), { level: 0 }]]);
  const bytes = new Uint8Array(await stored.arrayBuffer());
  const view = new DataView(bytes.buffer);
  for (let offset = 0; offset + 46 <= bytes.length; offset++) {
    const signature = view.getUint32(offset, true);
    if (signature === 0x04034b50) view.setUint16(offset + 8, compression, true);
    if (signature === 0x02014b50) view.setUint16(offset + 10, compression, true);
  }
  let writes = 0;
  await assert.rejects(packageArchive({ files: [] }, { executable: new Uint8Array([1]), modules: [] }, "program.elf",
    new Blob([bytes]), { async file() { writes++; throw new Error("destination opened"); } }, () => {}, true), /Unsupported ZIP compression/u);
  assert.equal(writes, 0);
}
for (const mode of [0o010644, 0o020644, 0o060644, 0o140644]) {
  const special = await zip([["libs/special", new Uint8Array([1]), { versionMadeBy: 0x31e, externalFileAttributes: (mode << 16) >>> 0 }]]);
  let writes = 0;
  await assert.rejects(packageArchive({ files: [] }, { executable: new Uint8Array([1]), modules: [] }, "program.elf",
    special, { async file() { writes++; throw new Error("destination opened"); } }, () => {}, true), /special files/u);
  assert.equal(writes, 0);
}
