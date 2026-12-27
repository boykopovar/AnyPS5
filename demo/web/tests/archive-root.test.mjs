import assert from "node:assert/strict";
import { register } from "node:module";
import { fileURLToPath, pathToFileURL } from "node:url";
import path from "node:path";

register("./cdn-loader.mjs", import.meta.url, { data: { url: process.env.ANYPS5_TEST_ZIP_URL, path: process.env.ANYPS5_TEST_ZIP_PATH } });
const webRoot = process.argv[2] ?? fileURLToPath(new URL("..", import.meta.url));
const { Archive, DirectoryWriter } = await import(pathToFileURL(path.join(webRoot, "archive.mjs")));
const { BlobWriter, Uint8ArrayReader, ZipWriter } = await import(process.env.ANYPS5_TEST_ZIP_URL);
const header = new Uint8Array([127, 69, 76, 70]);

async function zipped(entries) {
  const writer = new ZipWriter(new BlobWriter(), { useWebWorkers: false, useCompressionStream: false });
  for (const [name, directory, bytes = header, options = {}] of entries) await writer.add(name, directory ? undefined : new Uint8ArrayReader(bytes), { directory, ...options });
  return writer.close();
}

const { packageArchive } = await import(pathToFileURL(path.join(webRoot, "archive.mjs")));
const libraryBundle = await zipped([["libs/provider.prx", false]]);
for (const count of [4096, 4097]) {
  const files = [
    { path: "title/eboot.bin", file: new Blob([header]) },
    ...Array.from({ length: count }, (_, index) => ({
      path: `title/sce_module/module${index}.prx`, file: new Blob([header])
    }))
  ];
  const archive = new Archive(files);
  try {
    if (count === 4096) assert.equal((await archive.inspect(() => {})).modules, 4096);
    else await assert.rejects(archive.inspect(() => {}), /4097.*4096/u);
  } finally { await archive.close(); }
}

for (const moduleDirectories of [["sce_modules"], ["prx"], ["sce_module", "prx"], ["sce_modules", "prx"]]) {
  const entries = [["title/main.elf", false], ...moduleDirectories.map((name, index) => [`title/${name}/module${index}.prx`, false])];
  const nested = `${moduleDirectories[0]}/assets/model.bin`;
  entries.push([`title/${nested}`, false, header]);
  const folder = entries.map(([name, , bytes = header]) => ({path: name, file: new Blob([bytes])}));
  for (const selection of [await zipped(entries), folder]) {
    const archive = new Archive(selection);
    try {
      const summary = await archive.inspect(() => {});
      assert.equal(summary.root, "title/");
      assert.equal(summary.modules, moduleDirectories.length);
      assert.equal(summary.warnings.some(warning => warning.key === "warnModulesMissing"), false);
      const input = await archive.conversionInput("linux", false, () => {});
      assert.deepEqual(input.modules.map(module => module.name).sort(), moduleDirectories.map((name, index) => `${name}/module${index}.prx`).sort());
      const written = [];
      const asset = [];
      const modules = input.modules.map(module => ({name: `app0/${module.name}.guest.prx`, bytes: header}));
      await packageArchive(archive, {executable: header, modules}, "main", libraryBundle, {
        async directory(name) { written.push(name); },
        async file(name) {
          written.push(name);
          return new WritableStream({ write(chunk) { if (name === `app0/${nested}`) asset.push(...chunk); } });
        }
      }, () => {}, true);
      for (const module of modules) assert(written.includes(module.name));
      assert.deepEqual(asset, [...header]);
    } finally { await archive.close(); }
  }
}
for (const directory of ["Media/Modules", "Media/Plugins"]) {
  for (const suffix of ["prx", "sprx", "suprx", "debug_prx", "bin"]) {
    const name = `title/${directory}/provider.${suffix}`;
    const entries = [["title/main.elf", false], [name, false]];
    for (const selection of [await zipped(entries), entries.map(([path, , bytes = header]) => ({ path, file: new Blob([bytes]) }))]) {
      const archive = new Archive(selection);
      try {
        const summary = await archive.inspect(() => {});
        assert.equal(summary.modules, 1);
        assert(!summary.warnings.some(warning => warning.key === "warnModulesMissing"));
        const input = await archive.conversionInput("linux", false, () => {});
        assert.deepEqual(input.modules, [{ name: `${directory}/provider.${suffix}`, bytes: header }]);
      } finally { await archive.close(); }
    }
  }
}
const container = new Uint8Array(1024);
container.set([0x4f, 0x15, 0x3d, 0x1d]);
for (const [main, library] of [[header, header], [container, container], [header, container], [container, header]]) {
  const entries = [["title/eboot.bin", false, main], ["title/libfmod.prx", false, library], ["title/old.prx.guest.prx", false, library], ["title/sce_module/libc.prx", false, library]];
  for (const selection of [await zipped(entries), entries.map(([path, , bytes]) => ({ path, file: new Blob([bytes]) }))]) {
    const archive = new Archive(selection);
    try {
      const summary = await archive.inspect(() => {});
      assert.equal(summary.root, "title/");
      assert.equal(summary.name, "eboot.bin");
      assert.deepEqual(archive.modules.map(item => item.name).sort(), ["libfmod.prx", "sce_module/libc.prx"]);
      if (main !== header || library !== header) continue;
      const input = await archive.conversionInput("linux", false, () => {});
      assert(input.modules.some(module => module.name === "libfmod.prx"));
      const written = [];
      await packageArchive(archive, { executable: header, modules: [{ name: "app0/libfmod.prx.guest.prx", bytes: header }] }, "eboot.elf", libraryBundle, {
        async directory(name) { written.push(name); },
        async file(name) { written.push(name); return new WritableStream(); }
      }, () => {}, true);
      assert(written.includes("app0/libfmod.prx") && written.includes("app0/libfmod.prx.guest.prx"));
    } finally { await archive.close(); }
  }
}
for (const bytes of [header, container]) {
  const archive = new Archive(await zipped([["title/main.prx", false, bytes], ["title/sce_module/libc.prx", false]]));
  try {
    assert.equal((await archive.inspect(() => {})).name, "main.prx");
    assert.deepEqual(archive.modules.map(item => item.name), ["sce_module/libc.prx"]);
  } finally { await archive.close(); }
}
{
  const archive = new Archive(await zipped([["title/eboot.bin", false], ["title/libfmod.prx", false, container.subarray(0, 4)]]));
  try {
    assert.deepEqual((await archive.inspect(() => {})).warnings.find(warning => warning.key === "warnSelfModuleSkipped"),
      { key: "warnSelfModuleSkipped", values: { names: "libfmod.prx" } });
  } finally { await archive.close(); }
}
for (const directory of ["Media/Modules", "Media/Plugins"]) {
  const archive = new Archive(await zipped([
    ["title/main.elf", false],
    [`title/${directory}/readme.txt`, false, new TextEncoder().encode("Unity asset")],
    [`title/${directory}/assets/unrelated.elf`, false],
    [`title/${directory}/provider.guest.prx`, false],
    [`title/${directory}/encrypted.prx`, false, new Uint8Array([0x4f, 0x15, 0x3d, 0x1d])]
  ]));
  try {
    const summary = await archive.inspect(() => {});
    assert.equal(summary.root, "title/");
    assert.equal(summary.modules, 0);
    assert.deepEqual(summary.warnings.find(warning => warning.key === "warnSelfModuleSkipped"),
      { key: "warnSelfModuleSkipped", values: { names: `${directory}/encrypted.prx` } });
  } finally { await archive.close(); }
}
for (const entries of [
  [["main.elf", false], ["sce_module/a.prx", false], ["sce_modules/b.prx", false]],
  [["main.elf", false], ["sce_module/", true], ["sce_modules/", true]]
]) {
  const archive = new Archive(await zipped(entries));
  try { await assert.rejects(archive.inspect(() => {}), /Both sce_module and sce_modules/); }
  finally { await archive.close(); }
}
for (const conflict of ["sce_module/provider.guest.prx/child", "sce_module/PROVIDER.GUEST.PRX/child", "sce_module/provider.guest.prx/"]) {
  const input = new Archive(await zipped([["main.elf", false], ["sce_module/provider.prx", false], [conflict, conflict.endsWith("/")]]));
  try {
    await input.inspect(() => {});
    const written = [];
    const destination = {
      async directory(name) { written.push(name); },
      async file(name) { written.push(name); return new WritableStream(); }
    };
    const converted = { executable: header, modules: [{ name: "app0/sce_module/provider.guest.prx", bytes: header }] };
    await assert.rejects(packageArchive(input, converted, "main", libraryBundle, destination, () => {}, true), /Output path collision/);
    assert.deepEqual(written, []);
  } finally { await input.close(); }
}

const distinctOutput = new Archive(await zipped([["main.elf", false], ["sce_module/provider.prx", false], ["assets/", true]]));
try {
  await distinctOutput.inspect(() => {});
  const written = [];
  await packageArchive(distinctOutput, { executable: header, modules: [{ name: "app0/sce_module/provider.guest.prx", bytes: header }] },
    "main", libraryBundle, {
      async directory(name) { written.push(name); },
      async file(name) { written.push(name); return new WritableStream(); }
    }, () => {}, true);
  assert(written.includes("app0/assets/"));
  assert(written.includes("app0/sce_module/provider.guest.prx"));
  assert(written.includes("libs/provider.prx"));
} finally { await distinctOutput.close(); }

const metadata = new Uint8Array(86);
const metadataView = new DataView(metadata.buffer);
metadataView.setUint32(0, 0x00051607);
metadataView.setUint32(4, 0x00020000);
metadataView.setUint16(24, 2);
metadataView.setUint32(26, 9);
metadataView.setUint32(30, 50);
metadataView.setUint32(34, 32);
metadataView.setUint32(38, 2);
metadataView.setUint32(42, 82);
metadataView.setUint32(46, 4);
const app = [["Title/main.elf", false], ["Title/sce_module/provider.prx", false]];
const sidecars = [["__MACOSX/Title/._main.elf", false, metadata], ["__MACOSX/Title/sce_module/._provider.prx", false, metadata]];
for (const directories of [[], ["Title/", "Title/sce_module/", "__MACOSX/", "__MACOSX/Title/", "__MACOSX/Title/sce_module/"]]) {
  const archive = new Archive(await zipped([...directories.map(name => [name, true]), ...app, ...sidecars, ["__MACOSX/._Title", false, metadata]]));
  try {
    const summary = await archive.inspect(() => {});
    assert.equal(summary.root, "Title/");
    assert.equal(summary.files, 2);
    assert.equal(summary.modules, 1);
    assert.equal(summary.selectedBytes, 8);
    assert.equal(summary.totalBytes, 8 + metadata.length * 3);
    assert.equal(summary.retainedBytes, 8);
    assert.equal(summary.retainedEntryCount, archive.files.length);
    assert(!archive.files.some(item => item.name.includes("__MACOSX")));
    for (const target of ["linux", "windows"]) {
      const input = await archive.conversionInput(target, false, () => {});
      assert.deepEqual(input.executable, header);
      assert.equal(input.modules[0].name, "sce_module/provider.prx");
      assert.deepEqual(input.modules[0].bytes, header);
    }
  } finally { await archive.close(); }
}

for (const prefix of ["__macosx", "__MacOsX"]) {
  for (const directories of [[], ["Title/", "Title/sce_module/", `${prefix}/`, `${prefix}/Title/`, `${prefix}/Title/sce_module/`]]) {
    const archive = new Archive(await zipped([
      ...directories.map(name => [name, true]),
      ...app,
      [`${prefix}/Title/._main.elf`, false, metadata],
      [`${prefix}/Title/sce_module/._provider.prx`, false, metadata],
      [`${prefix}/._Title`, false, metadata]
    ]));
    try {
      const summary = await archive.inspect(() => {});
      assert.equal(summary.root, "Title/");
      assert.equal(summary.files, 2);
      assert.equal(summary.modules, 1);
      assert.deepEqual(archive.files.filter(item => !item.entry.directory).map(item => item.name), ["main.elf", "sce_module/provider.prx"]);
      assert(!archive.files.some(item => item.name.toLowerCase().startsWith("__macosx")));
    } finally { await archive.close(); }
  }
}

const wrongMagic = metadata.slice();
wrongMagic[3] = 0;
const wrongVersion = metadata.slice();
wrongVersion[5] = 1;
const oversizedTable = metadata.slice();
new DataView(oversizedTable.buffer).setUint16(24, 100);
const invalidDescriptors = [];
for (const [position, value] of [
  [26, 0], [26, 1], [38, 9], [30, 0], [30, 49],
  [30, 0xffffffff], [34, 0xffffffff], [42, 83], [42, 87]
]) {
  const invalid = metadata.slice();
  new DataView(invalid.buffer).setUint32(position, value);
  invalidDescriptors.push(invalid);
}
const emptyBeforeTable = metadata.slice();
new DataView(emptyBeforeTable.buffer).setUint32(30, 25);
new DataView(emptyBeforeTable.buffer).setUint32(34, 0);
invalidDescriptors.push(emptyBeforeTable);
const emptyPastEnd = metadata.slice();
new DataView(emptyPastEnd.buffer).setUint32(42, 87);
new DataView(emptyPastEnd.buffer).setUint32(46, 0);
invalidDescriptors.push(emptyPastEnd);
for (const extra of [
  [["__MACOSX/Title/._main.elf", false, wrongMagic]],
  [["__MACOSX/Title/._main.elf", false, wrongVersion]],
  [["__MACOSX/Title/._main.elf", false, metadata.subarray(0, 25)]],
  [["__MACOSX/Title/._main.elf", false, oversizedTable]],
  ...invalidDescriptors.map(bytes => [["__MACOSX/Title/._main.elf", false, bytes]]),
  [["__MACOSX/Title/._absent.elf", false, metadata]],
  [...sidecars, ["__MACOSX/Title/readme", false, new Uint8Array([1])]],
  [...sidecars, ["__MACOSX/unrelated/", true]],
  [...sidecars, ["other/resource", false, new Uint8Array([1])]]
]) {
  const archive = new Archive(await zipped([...app, ...extra]));
  try { await assert.rejects(archive.inspect(() => {}), /This doesn't look like a PS5 app/); }
  finally { await archive.close(); }
}

for (const [offset, length] of [[0, 0], [50, 0], [86, 0]]) {
  const emptyEntry = metadata.slice();
  new DataView(emptyEntry.buffer).setUint32(30, offset);
  new DataView(emptyEntry.buffer).setUint32(34, length);
  const archive = new Archive(await zipped([["main.elf", false], ["__MACOSX/._main.elf", false, emptyEntry]]));
  try {
    assert.equal((await archive.inspect(() => {})).files, 1);
    assert.deepEqual(archive.files.map(item => item.name), ["main.elf"]);
  } finally { await archive.close(); }
}

for (const bytes of [wrongMagic, wrongVersion, metadata.subarray(0, 25), oversizedTable, ...invalidDescriptors]) {
  const name = "__MACOSX/._main.elf";
  const archive = new Archive(await zipped([["main.elf", false], [name, false, bytes]]));
  try {
    assert.equal((await archive.inspect(() => {})).files, 2);
    assert.deepEqual(archive.files.map(item => item.name), ["main.elf", name]);
  } finally { await archive.close(); }
}

for (const unrelated of [
  ["__MACOSX/readme", false, new Uint8Array([1])], ["__MACOSX/unrelated/", true],
  ["__MACOSX/__MACOSX/._._main.elf", false, metadata], ["__MACOSX/__MACOSX/", true]
]) {
  const archive = new Archive(await zipped([["main.elf", false], ["__MACOSX/._main.elf", false, metadata], unrelated]));
  try {
    await archive.inspect(() => {});
    assert.deepEqual(archive.files.map(item => item.name), ["main.elf", "__MACOSX/._main.elf", unrelated[0]]);
  } finally { await archive.close(); }
}

const knownDirectory = new Archive(await zipped([
  ["main.elf", false], ["assets/", true], ["__MACOSX/._main.elf", false, metadata], ["__MACOSX/assets/", true]
]));
try {
  await knownDirectory.inspect(() => {});
  assert.deepEqual(knownDirectory.files.map(item => item.name), ["main.elf", "assets/"]);
} finally { await knownDirectory.close(); }

for (const [entries, message] of [
  [[...app, ["__MACOSX/../._main.elf", false, metadata]], /Unsafe ZIP path/],
  [[...app, ...sidecars, ["__MACOSX/title/._MAIN.ELF", false, metadata]], /Duplicate ZIP path/],
  [[...app, ["__MACOSX/Title/._main.elf", false, metadata, { password: "metadata-password" }]], /Encrypted ZIP entries/],
  [[...app, ["__MACOSX/Title/._main.elf", false, metadata, { versionMadeBy: 0x31e, externalFileAttributes: (0o120777 << 16) >>> 0 }]], /Links and special files/],
  [[["Title/", true], ["__MACOSX/._Title", false, metadata]], /No files were selected/]
]) {
  const archive = new Archive(await zipped(entries));
  try { await assert.rejects(archive.inspect(() => {}), message); }
  finally { await archive.close(); }
}

const parents = ["outer/", "outer/inner/", "outer/inner/title/"];
for (const directories of [[], parents, [...parents].reverse()]) {
  const archive = new Archive(await zipped([
    ...directories.map(name => [name, true]), ["outer/inner/title/main.elf", false]
  ]));
  try {
    const summary = await archive.inspect(() => {});
    assert.equal(summary.root, "outer/inner/title/");
    assert.equal(summary.name, "main.elf");
    assert.equal(summary.files, 1);
    assert.deepEqual((await archive.conversionInput("linux", false, () => {})).executable, header);
  } finally { await archive.close(); }
}

{
  const originalFetch = globalThis.fetch;
  const originalSelf = globalThis.self;
  globalThis.self = { postMessage() {} };
  try {
    const { downloadLibraries } = await import(pathToFileURL(path.join(webRoot, "worker.mjs")));
    const bytes = Uint8Array.from({ length: 32 }, (_, index) => index);
    const sha256 = [...new Uint8Array(await crypto.subtle.digest("SHA-256", bytes))].map(byte => byte.toString(16).padStart(2, "0")).join("");
    const asset = { path: `libraries/linux-${sha256}.zip`, size: bytes.length, expandedBytes: 100, sha256 };
    let cancelled = false;
    let pulled = 0;
    const configureDownload = (chunks, size = bytes.length) => {
      cancelled = false;
      pulled = 0;
      globalThis.fetch = async url => {
        if (url === "./release.json") return Response.json({ tag: "v1", platforms: { linux: { ...asset, size } } });
        if (url.startsWith("https://api.github.com/")) return Response.json({ tag_name: "v1" });
        return new Response(new ReadableStream({
          pull(controller) {
            if (pulled < chunks.length) controller.enqueue(chunks[pulled++]);
            else controller.close();
          },
          cancel() { cancelled = true; }
        }));
      };
    };
    configureDownload(Array.from({ length: 8 }, () => bytes));
    await assert.rejects(downloadLibraries("linux"), /System library download is incomplete/);
    assert.equal(cancelled, true);
    assert(pulled < 8);
    for (const chunks of [[], [bytes.subarray(0, 31)]]) {
      configureDownload(chunks);
      await assert.rejects(downloadLibraries("linux"), /System library download is incomplete/);
    }
    configureDownload([bytes.subarray(0, 3), bytes.subarray(3)]);
    const downloaded = await downloadLibraries("linux");
    assert.deepEqual(new Uint8Array(await downloaded.file.arrayBuffer()), bytes);
    assert.equal(downloaded.expandedBytes, 100);
    for (const size of [-1, 1.5, 512 * 1024 * 1024 + 1]) {
      configureDownload([bytes], size);
      await assert.rejects(downloadLibraries("linux"), /Invalid release manifest/);
      assert.equal(pulled, 0);
    }
  } finally {
    globalThis.fetch = originalFetch;
    if (originalSelf === undefined) delete globalThis.self;
    else globalThis.self = originalSelf;
  }
}

const folder = new Archive([{ path: "outer/inner/title/main.elf", file: new Blob([header]) }]);
try { assert.equal((await folder.inspect(() => {})).root, "outer/inner/title/"); }
finally { await folder.close(); }

const reservedEntries = [["prx/eboot.bin", false], ["prx/sce_module/provider.prx", false]];
const pickedReserved = new Archive(reservedEntries.map(([name]) => ({ path: name, file: new Blob([header]) })));
try {
  const summary = await pickedReserved.inspect(() => {});
  assert.equal(summary.root, "prx/");
  assert.equal(summary.name, "eboot.bin");
  assert.equal(summary.modules, 1);
  assert(summary.warnings.some(warning => warning.key === "warnSceSysMissing"));
} finally { await pickedReserved.close(); }

const reservedZip = new Archive(await zipped(reservedEntries));
try { await assert.rejects(reservedZip.inspect(() => {}), /This doesn't look like a PS5 app/); }
finally { await reservedZip.close(); }

const modulesOnly = new Archive([{ path: "prx/provider.prx", file: new Blob([header]) }]);
try { await assert.rejects(modulesOnly.inspect(() => {}), /This doesn't look like a PS5 app/); }
finally { await modulesOnly.close(); }

const emptySiblings = new Archive(await zipped([
  ["empty/", true], ["outer/", true], ["outer/empty/child/", true],
  ["outer/title/main.elf", false], ["outer/title/sce_module/", true], ["outer/title/assets/", true]
]));
try {
  const summary = await emptySiblings.inspect(() => {});
  assert.equal(summary.root, "outer/title/");
  assert.deepEqual(emptySiblings.files.map(item => item.name).sort(), ["assets/", "main.elf", "sce_module/"]);
  assert.deepEqual((await emptySiblings.conversionInput("windows", false, () => {})).executable, header);
} finally { await emptySiblings.close(); }

const siblings = new Archive(await zipped([["outer/", true], ["outer/main.elf", false], ["other/resource", false]]));
try { await assert.rejects(siblings.inspect(() => {}), /This doesn't look like a PS5 app/); }
finally { await siblings.close(); }

for (const [entries, message] of [
  [[["photo.jpg", false, new Uint8Array([255, 216, 255])]], "This doesn't look like a PS5 app. Choose the dumped game folder (the one containing sce_sys and sce_module), or a ZIP of it."],
  [[["sce_sys/param.json", false, new TextEncoder().encode("{}")]], "No game executable (eboot.bin) was found next to sce_sys. Make sure the dump is complete and decrypted."],
  [[["main.elf", false], ["other.elf", false], ["sce_sys/param.json", false, new TextEncoder().encode("{}")]], "Found 2 executables next to sce_sys (main.elf, other.elf). The app folder should contain exactly one, usually eboot.bin."]
]) {
  const archive = new Archive(await zipped(entries));
  try { await assert.rejects(archive.inspect(() => {}), { message }); }
  finally { await archive.close(); }
}

function selfFile(magic, encrypted = false) {
  const bytes = new Uint8Array(0x400);
  bytes.set(magic);
  bytes[0x18] = 2;
  bytes[0x20] = 4;
  bytes[0x40] = encrypted ? 6 : 4;
  return bytes;
}
const plainSelf = selfFile([0x4f, 0x15, 0x3d, 0x1d]);
const kernelSelf = selfFile([0x54, 0x14, 0xf5, 0xee]);
const encryptedSelf = selfFile([0x54, 0x14, 0xf5, 0xee], true);
for (const [files, chosen] of [
  [{ "eboot.bin": plainSelf, "helper.elf": header }, "eboot.bin"],
  [{ "eboot.bin": kernelSelf, "helper.elf": header, "updater.elf": header }, "eboot.bin"],
  [{ "EBOOT.BIN": plainSelf, "helper.elf": plainSelf }, "EBOOT.BIN"],
  [{ "eboot.bin": header, "helper.elf": header }, "eboot.bin"],
  [{ "eboot.bin": plainSelf, "eboot.elf": header, "helper.elf": header }, "eboot.elf"],
  [{ "eboot.bin": encryptedSelf, "eboot.bin.esbak": header }, "eboot.bin.esbak"],
  [{ "eboot.bin": header, "eboot.bin.esbak": header }, "eboot.bin"],
  [{ "eboot.bin": encryptedSelf, "game.elf": header }, "game.elf"],
  [{ "eboot.bin": encryptedSelf }, "eboot.bin"],
  [{ "eboot.bin": encryptedSelf, "game.elf": header, "other.elf": header }, null],
  [{ "eboot.elf": header, "eboot.dec.elf": header }, null],
  [{ "game.self": plainSelf, "other.self": plainSelf }, null]
]) {
  for (const [root, refusal] of [["title/", /Found 2 executables next to sce_sys/], ["prx/", /This doesn't look like a PS5 app/]]) {
    const entries = [...Object.entries(files).map(([name, bytes]) => [root + name, false, bytes]), [root + "sce_sys/param.json", false, new TextEncoder().encode("{}")]];
    for (const selection of [await zipped(entries), entries.map(([name, , bytes]) => ({ path: name, file: new Blob([bytes]) }))]) {
      const archive = new Archive(selection);
      try {
        if (chosen === null) await assert.rejects(archive.inspect(() => {}), refusal);
        else {
          const summary = await archive.inspect(() => {});
          assert.equal(summary.name, chosen);
          assert.equal(summary.root, root);
          assert.equal(summary.files, entries.length);
        }
      } finally { await archive.close(); }
    }
  }
}

for (const cleanupRejects of [false, true]) {
  const failure = new Error("input read failed");
  let aborted = false;
  const output = new WritableStream({ abort(reason) {
    aborted = true;
    assert.equal(reason, failure);
    if (cleanupRejects) throw new Error("abort failed");
  } });
  const source = new ReadableStream({ start(controller) { controller.error(failure); } });
  const writer = new DirectoryWriter({ async file() { return output; } });
  await assert.rejects(writer.add("example.bin", source), error => error === failure);
  assert.equal(aborted, true);
  assert.equal(output.locked, false);
  assert.equal(source.locked, false);
}

{
  const failure = new Error("progress failed");
  let cancelled = false;
  let aborted = false;
  const source = new ReadableStream({
    start(controller) { controller.enqueue(new Uint8Array([1])); },
    cancel(reason) { cancelled = true; assert.equal(reason, failure); throw new Error("cancel failed"); }
  });
  const output = new WritableStream({ abort(reason) { aborted = true; assert.equal(reason, failure); } });
  const writer = new DirectoryWriter({ async file() { return output; } });
  await assert.rejects(writer.add("example.bin", source, { onprogress() { throw failure; } }), error => error === failure);
  assert.equal(cancelled, true);
  assert.equal(aborted, true);
  assert.equal(output.locked, false);
  assert.equal(source.locked, false);
}

{
  const failure = new Error("blob read failed");
  let aborted = false;
  const output = new WritableStream({ abort(reason) {
    aborted = true;
    assert.equal(reason, failure);
    throw new Error("abort failed");
  } });
  const source = { size: 1, async init() {}, async readUint8Array() { throw failure; } };
  const writer = new DirectoryWriter({ async file() { return output; } });
  await assert.rejects(writer.add("example.bin", source), error => error === failure);
  assert.equal(aborted, true);
  assert.equal(output.locked, false);
}
