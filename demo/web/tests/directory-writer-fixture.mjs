import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import vm from "node:vm";
import { translate } from "../i18n.mjs";

const context = vm.createContext({ Uint8Array, Blob, ReadableStream, WritableStream, TransformStream, AbortController, DataView });
const module = new vm.SourceTextModule(readFileSync(new URL("../archive.mjs", import.meta.url), "utf8"), { context });
await module.link(async name => {
  const exports = name.startsWith("https:") ? {
    BlobReader: class {},
    Uint8ArrayReader: class { constructor(bytes) { this.bytes = bytes; this.size = bytes.length; } async init() {} async readUint8Array(offset, count) { return this.bytes.subarray(offset, offset + count); } },
    ZipReader: class { async getEntries() { return [{ filename: "libs/provider.prx", compressionMethod: 0, uncompressedSize: 4, externalFileAttributes: 0, async getData(destination) { const writer = destination.getWriter(); try { await writer.write(new Uint8Array(4)); await writer.close(); } finally { writer.releaseLock(); } } }]; } async close() {} },
    ZipWriter: class {}, configure() {}
  } : name === "./i18n.mjs" ? { translate }
    : await import("../batch.mjs");
  return new vm.SyntheticModule(Object.keys(exports), function() { for (const [key, value] of Object.entries(exports)) this.setExport(key, value); }, { context });
});
await module.evaluate();
const { Archive, DirectoryWriter, batchMemoryEstimate, MEMORY_LIMIT, packageArchive } = module.namespace;
let scenarios = 0;
async function testDirectoryEntryBudget(count) {
  const archive = new Archive([]);
  archive.reader = {
    async *getEntriesGenerator() {
      yield { filename: "outer/", directory: true, uncompressedSize: 0 };
      yield { filename: "other/", directory: true, uncompressedSize: 0 };
      yield {
        filename: "outer/main.elf", compressionMethod: 0, uncompressedSize: 4,
        async getData(stream) { await stream.getWriter().write(Uint8Array.of(127, 69, 76, 70)); }
      };
      for (let i = 0; i < count; i++) yield { filename: `outer/empty${i}/`, directory: true, uncompressedSize: 0 };
    }
  };
  const summary = await archive.inspect(() => {});
  assert.equal(summary.root, "outer/");
  assert.equal(summary.files, 1);
  assert.equal(summary.entryCount, count + 1);
  assert.equal(summary.totalBytes, 4);
  return summary;
}

const plain = await testDirectoryEntryBudget(0);
const directories = await testDirectoryEntryBudget(250);
for (const target of ["linux", "windows"]) {
  const base = batchMemoryEstimate([plain], target, 0);
  assert.equal(batchMemoryEstimate([directories], target, 0), base + 250 * 1024);
  const libraryBytes = MEMORY_LIMIT - base - 1024;
  assert.ok(batchMemoryEstimate([plain], target, libraryBytes) < MEMORY_LIMIT);
  assert.ok(batchMemoryEstimate([directories], target, libraryBytes) > MEMORY_LIMIT);
}
scenarios++;

let opened = 0;
await assert.rejects(new DirectoryWriter({ async file() { opened++; return new WritableStream(); } }).add("file", { async init() { throw new Error("init failed"); } }), /init failed/);
assert.equal(opened, 0);
scenarios++;
let directory = false;
await new DirectoryWriter({ async directory() { directory = true; }, async file() { throw new Error("unexpected file"); } }).add("dir/", null, { directory: true });
assert.equal(directory, true);
scenarios++;
const order = [];
const chunks = [];
let closed = false;
const output = new WritableStream({ write(value) { chunks.push(new Uint8Array(value)); }, close() { closed = true; } });
const source = { size: 150000, async init() { order.push("init"); }, async readUint8Array(offset, count) { assert.ok(count <= 65536); return Uint8Array.from({ length: count }, (_, index) => (offset + index) % 251); } };
const progress = [];
await new DirectoryWriter({ async file() { order.push("file"); return output; } }).add("file", source, { onprogress: count => progress.push(count) });
assert.deepEqual(progress, [65536, 131072, 150000]);
assert.deepEqual(order, ["init", "file"]);
assert.equal(Buffer.concat(chunks).length, 150000);
assert.equal(Buffer.concat(chunks)[149999], 149999 % 251);
assert.equal(closed, true);
assert.equal(output.locked, false);
scenarios++;
let writes = 0;
const failedProgress = [];
const secondWriteFails = new WritableStream({ write() { writes++; if (writes === 2) throw new Error("second write failed"); } });
await assert.rejects(new DirectoryWriter({ async file() { return secondWriteFails; } }).add("file", source, { onprogress: count => failedProgress.push(count) }), /second write failed/);
assert.deepEqual(failedProgress, [65536]);
assert.equal(secondWriteFails.locked, false);
scenarios++;
let aborted = false;
const brokenOutput = new WritableStream({ abort() { aborted = true; } });
await assert.rejects(new DirectoryWriter({ async file() { return brokenOutput; } }).add("file", { size: 1, async init() {}, async readUint8Array() { throw new Error("read failed"); } }), /read failed/);
assert.equal(aborted, true);
assert.equal(brokenOutput.locked, false);
scenarios++;
const streaming = new ReadableStream({ start(controller) { controller.enqueue(new Uint8Array(150000)); controller.close(); } });
let maximumWrite = 0;
let total = 0;
const streamed = new WritableStream({ write(value) { maximumWrite = Math.max(maximumWrite, value.length); total += value.length; } });
await new DirectoryWriter({ async file() { return streamed; } }).add("file", streaming);
assert.equal(total, 150000);
assert.ok(maximumWrite <= 65536);
assert.equal(streaming.locked, false);
assert.equal(streamed.locked, false);
scenarios++;
let preflightWrites = 0;
await assert.rejects(packageArchive({ files: [] }, { executable: new Uint8Array([7]), modules: [] }, "main.exe",
  new Blob([]), { async directory() {}, async file() { preflightWrites++; return new WritableStream(); } },
  () => {}, true, { expandedLibraryBytes: 3 }), /release manifest/u);
assert.equal(preflightWrites, 0);
scenarios++;
const packageProgress = [];
const writtenPaths = [];
const generatedBytes = new Uint8Array(150000);
const moduleBytes = new Uint8Array(4);
await packageArchive({ files: [] }, {
  executable: generatedBytes,
  modules: [{ name: "app0/sce_module/runtime.prx", bytes: moduleBytes }]
}, "main.exe", new Blob([]), {
  async directory() {},
  async file(name) {
    writtenPaths.push(name);
    return new WritableStream();
  }
}, info => packageProgress.push(info), true, { expandedLibraryBytes: 4 });
assert(writtenPaths.includes("main.exe"));
assert(writtenPaths.includes("app0/sce_module/runtime.prx"));
assert.deepEqual(packageProgress.filter(info => info.input === "main.exe").map(info => [info.completed, info.total]), [[65536, 150000], [131072, 150000], [150000, 150000]]);
assert.deepEqual(packageProgress.filter(info => info.input === "app0/sce_module/runtime.prx").map(info => [info.completed, info.total]), [[4, 4]]);
scenarios++;
let cancelled = false;
const pending = new ReadableStream({ pull(controller) { controller.enqueue(new Uint8Array([1])); }, cancel() { cancelled = true; } });
const rejected = new WritableStream({ write() { throw new Error("write failed"); } });
await assert.rejects(new DirectoryWriter({ async file() { return rejected; } }).add("file", pending), /write failed/);
assert.equal(cancelled, true);
assert.equal(pending.locked, false);
assert.equal(rejected.locked, false);
scenarios++;
for (const cleanupFails of [false, true]) {
  const failure = new Error("open failed");
  let reason;
  const upstream = new ReadableStream({ cancel(error) {
    reason = error;
    if (cleanupFails) throw new Error("cancel failed");
  } });
  const writer = new DirectoryWriter({ async file() { throw failure; } });
  await assert.rejects(writer.add("file", upstream), error => error === failure);
  assert.equal(reason, failure);
  assert.equal(upstream.locked, false);
  scenarios++;
}
{
  let destinationOpened = false;
  const input = new ReadableStream();
  const reader = input.getReader();
  const writer = new DirectoryWriter({ async file() { destinationOpened = true; return new WritableStream(); } });
  await assert.rejects(writer.add("file", input), { name: "TypeError" });
  assert.equal(destinationOpened, false);
  reader.releaseLock();
  scenarios++;
}
console.log(JSON.stringify({ scenarios }));
