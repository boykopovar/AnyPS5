import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import vm from "node:vm";
import { webcrypto } from "node:crypto";
import { batchMemoryEstimate, batchOutputDirectory, MEMORY_LIMIT, PATCH_LIMIT } from "../batch.mjs";
import { translate } from "../i18n.mjs";
import { releaseAsset } from "../release-manifest.mjs";

const bytes = new Uint8Array([1, 2, 3]);
const digest = Buffer.from(await webcrypto.subtle.digest("SHA-256", bytes)).toString("hex");
const valid = target => ({ tag: "v1.2.3", platforms: { [target]: { size: 3, expandedBytes: 100, sha256: digest, path: `libraries/${target}-${digest}.zip` } } });

async function load(release, options = {}) {
  const requests = [];
  const progress = [];
  let cancelled = false;
  const context = vm.createContext({ console, Uint8Array, TextDecoder, Blob, ReadableStream, WritableStream, performance, crypto: webcrypto,
    self: { postMessage(event) { progress.push(event); } }, fetch: async url => {
      requests.push(url);
      if (options.fetchFailure) throw options.fetchFailure;
      if (url === "./release.json") return { ok: true, json: async () => release };
      if (url.startsWith("https:")) return options.latestResponse ?? (options.rateLimit ? { ok: false, status: 403, headers: new Map([["x-ratelimit-remaining", "0"]]) } : { ok: true, json: async () => ({ tag_name: release.tag }) });
      if (options.noBody) return new Response(null, { status: 204 });
      const contents = options.contents ?? bytes;
      if (options.readerChunks || options.readerFailure) {
        let index = 0;
        return { ok: true, body: { getReader() { return {
          async read() {
            if (options.readerFailure) throw options.readerFailure;
            return index < options.readerChunks.length ? { value: options.readerChunks[index++], done: false } : { done: true };
          },
          async cancel() { options.readerStats.cancelled = true; },
          releaseLock() { options.readerStats.released = true; }
        }; } } };
      }
      return { ok: true, body: options.streamFailure
        ? new ReadableStream({ pull() { throw options.streamFailure; }, cancel() { cancelled = true; } })
        : new ReadableStream({ start(controller) { for (const chunk of options.chunks ?? [contents]) controller.enqueue(chunk); if (!options.keepOpen) controller.close(); }, cancel() { cancelled = true; } }) };
    } });
  const module = new vm.SourceTextModule(readFileSync(new URL("../worker.mjs", import.meta.url), "utf8"), {
    context
  });
  await module.link(async name => {
    const exports = name === "./batch.mjs" ? {
      batchMemoryEstimate: options.actualMemory ? batchMemoryEstimate : () => {},
      batchOutputDirectory,
      MEMORY_LIMIT: options.actualMemory ? MEMORY_LIMIT : 0,
      PATCH_LIMIT
    }
      : name === "./i18n.mjs" ? { translate }
      : name === "./release-manifest.mjs" ? { releaseAsset }
      : { Archive: options.Archive ?? class {}, CONVERSION_LIMIT: 0, createPackageWriter() {},
          async loadRelinker() {
            if (options.loadRelinkerFailure) throw options.loadRelinkerFailure;
            if (!options.native) throw new Error("fixture-stop");
            return options.native;
          },
          packageArchive: options.packageArchive ?? (() => {}) };
    return new vm.SyntheticModule(Object.keys(exports), function() { for (const [key, value] of Object.entries(exports)) this.setExport(key, value); }, { context });
  });
  await module.evaluate();
  return { api: module.namespace, self: context.self, requests, progress, cancelled: () => cancelled };
}

const invalid = [null, [], {}, { tag: "v1", platforms: null }, { ...valid("linux"), tag: "" }, { ...valid("linux"), tag: "v1." }];
for (const [key, value] of [["path", `libraries/windows-${digest}.zip`], ["path", "libraries/linux-a.zip"], ["sha256", null], ["sha256", "a".repeat(63)], ["sha256", 123], ["size", 0], ["size", -1], ["size", 1.5], ["size", "3"], ["size", 512 * 1024 * 1024 + 1], ["expandedBytes", -1], ["expandedBytes", 1.5], ["expandedBytes", null], ["expandedBytes", 512 * 1024 * 1024 + 1]]) {
  const release = valid("linux");
  release.platforms.linux[key] = value;
  invalid.push(release);
}
for (const release of invalid) {
  const { api, requests } = await load(release);
  await assert.rejects(api.downloadLibraries("linux"), /Invalid release manifest/);
  assert.deepEqual(requests, ["./release.json"]);
}
const unsupported = await load(valid("linux"));
await assert.rejects(unsupported.api.downloadLibraries("macos"), /Invalid library target/);
assert.deepEqual(unsupported.requests, []);
const localTypeError = await load(valid("linux"), { Archive: class {
  async inspect() { throw new TypeError("invalid local archive metadata"); }
  async close() {}
} });
await localTypeError.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "broken.zip" }] } });
assert.deepEqual(localTypeError.requests, []);
assert.equal(localTypeError.progress.find(item => item.type === "error")?.message,
  translate("en", "converterFailure", { message: "invalid local archive metadata" }));
const networkArchive = class {
  async inspect() { return { selectedBytes: 0 }; }
  async conversionInput() { return { outputName: "app.elf" }; }
  async close() {}
};
const rejectedFetch = await load(valid("linux"), { fetchFailure: new TypeError("network unavailable"), Archive: networkArchive, native: { Convert() { return { ok: true }; } } });
await rejectedFetch.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "game.zip" }] } });
await rejectedFetch.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode: "memory" } });
assert.equal(rejectedFetch.progress.find(item => item.type === "error")?.message, translate("en", "cannotReachReleaseFiles"));
const streamReaderStats = { cancelled: false, released: false };
const rejectedStream = await load(valid("linux"), {
  readerChunks: [], readerFailure: new TypeError("stream disconnected"), readerStats: streamReaderStats,
  Archive: networkArchive, native: { Convert() { return { ok: true }; } }
});
await rejectedStream.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "game.zip" }] } });
await rejectedStream.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode: "memory" } });
assert.equal(rejectedStream.progress.find(item => item.type === "error")?.message, translate("en", "cannotReachReleaseFiles"));
assert.equal(streamReaderStats.cancelled, true);
assert.equal(streamReaderStats.released, true);
const localConverterTypeError = await load(valid("linux"), {
  Archive: networkArchive,
  loadRelinkerFailure: new TypeError("converter module failed to load")
});
await localConverterTypeError.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "game.zip" }] } });
await localConverterTypeError.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode: "memory" } });
assert.equal(localConverterTypeError.progress.find(item => item.type === "error")?.message,
  translate("en", "converterFailure", { message: "converter module failed to load" }));
assert.equal(localConverterTypeError.requests.length, 3);
for (const [mode, measuredBytes, expectedNativeCalls, expectedComplete] of [
  ["memory", 31_457_255, 2, true],
  ["memory", 31_457_256, 1, false],
  ["zip", 40 * 1024 * 1024, 2, true]
]) {
  let nativeCalls = 0;
  let closes = 0;
  const measuredInputs = [
    { name: "first.zip", file: { measuredBytes } },
    { name: "second.zip", file: { measuredBytes } }
  ];
  const cumulative = await load(valid("linux"), {
    actualMemory: true,
    Archive: class {
      constructor(file) { this.file = file; }
      async inspect() {
        return { pendingSelf: true, selectedBytes: 0, windowsSelectedBytes: 0, retainedBytes: 0, totalBytes: 0, retainedEntryCount: 0, entryCount: 0, files: 0 };
      }
      async conversionInput() { return { outputName: "app.elf", selectedBytes: this.file.measuredBytes }; }
      async close() { closes++; }
    },
    native: { Convert() { nativeCalls++; return { ok: true }; } },
    async packageArchive() {}
  });
  await cumulative.self.onmessage({ data: { type: "inspect", locale: "en", inputs: measuredInputs } });
  await cumulative.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode } });
  assert.equal(nativeCalls, expectedNativeCalls);
  assert.equal(closes, 4);
  assert.equal(cumulative.progress.some(item => item.type === "complete"), expectedComplete);
  assert.equal(cumulative.progress.some(item => item.type === "error"), !expectedComplete);
}
{
  let inspections = 0;
  let conversionLocale;
  const cachedArchive = await load(valid("linux"), {
    Archive: class {
      async inspect() { inspections++; return { selectedBytes: 0 }; }
      async conversionInput(target, _toIntel, _report, locale) {
        conversionLocale = locale;
        throw new Error(translate(locale, "selectedTooLarge", { target }));
      }
      async close() {}
    },
    native: { Convert() { return { ok: true }; } }
  });
  await cachedArchive.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "game.zip" }] } });
  await cachedArchive.self.onmessage({ data: { type: "convert", locale: "de", target: "linux", mode: "memory" } });
  const error = cachedArchive.progress.find(item => item.type === "error");
  assert.equal(conversionLocale, "de");
  assert.equal(inspections, 1);
  assert.equal(error?.message, translate("de", "errorPrefixed", {
    name: "game.zip", message: translate("de", "selectedTooLarge", { target: "linux" })
  }));
  assert.equal(cachedArchive.requests.length, 3);
}
const workerProgress = await load(valid("linux"), { Archive: class {
  async inspect(report) {
    report({ phase: translate("en", "inspectingFiles"), phaseKey: "inspectingFiles", input: "main.elf", completed: 1, total: 2 });
    return {};
  }
  async close() {}
} });
await workerProgress.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "game.zip" }] } });
const event = workerProgress.progress.find(item => item.type === "progress");
assert.equal(event.phaseKey, "inspectingFiles");
assert.equal(event.phase, translate("en", "inspectingFiles"));
assert.equal(event.appName, "game.zip");
assert.equal(event.completed, 1);
await workerProgress.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode: "memory" } });
assert(workerProgress.progress.some(item => item.type === "progress" && item.phaseKey === "phaseLoadingConverter"));
const invalidArchiveName = "very-long-selected-input-component-component-component.zip";
const invalidArchive = { name: invalidArchiveName, file: { invalid: true } };
for (const inputs of [[invalidArchive], [{ name: "good.zip", file: {} }, invalidArchive]]) {
  const inspection = await load(valid("linux"), { Archive: class {
    constructor(file) { this.file = file; }
    async inspect() {
      if (this.file.invalid) throw "No PS5 app fixture";
      return {};
    }
    async close() {}
  } });
  await inspection.self.onmessage({ data: { type: "inspect", locale: "en", inputs } });
  const message = inspection.progress.find(event => event.type === "error")?.message;
  assert.equal(message, inputs.length > 1 ? invalidArchiveName + ": No PS5 app fixture" : "No PS5 app fixture");
}

const revisionSha = "0123456789abcdef0123456789abcdef01234567";
for (const [revision, expectedRevision, target, toIntel] of [
  [revisionSha, revisionSha, "linux", true],
  [revisionSha, revisionSha, "windows", false],
  [undefined, null, "linux", false],
  [revisionSha + "\n", null, "linux", false],
  ["wrong", null, "linux", false]
]) {
  const release = { ...valid(target), revision };
  const archiveOptions = [];
  const conversion = await load(release, {
    Archive: class {
      async inspect() { return { selectedBytes: 0 }; }
      async conversionInput() { return { outputName: "app.elf" }; }
      async close() {}
    },
    native: { Convert() { return { ok: true }; } },
    async packageArchive(_archive, _converted, _name, _libraries, _destination, _report, _directory, options) {
      archiveOptions.push(options);
    }
  });
  await conversion.self.onmessage({ data: { type: "inspect", inputs: [{ name: "private source.zip" }] } });
  await conversion.self.onmessage({ data: { type: "convert", target, toIntel, mode: "memory" } });
  const complete = conversion.progress.find(item => item.type === "complete");
  const verified = conversion.progress.find(item => item.type === "verified-release");
  assert.ok(complete, JSON.stringify(conversion.progress));
  assert.ok(verified, JSON.stringify(conversion.progress));
  assert.equal(verified.release.tag, release.tag);
  assert.equal(verified.release.revision, expectedRevision);
  assert.equal(complete.release, release.tag);
  assert.equal(archiveOptions.length, 1);
  assert.equal(complete.revision, expectedRevision);
  assert.deepEqual(JSON.parse(JSON.stringify(archiveOptions[0].receipt)), {
    version: 1, release: { tag: release.tag, revision: expectedRevision }, target, toIntel, patchSupplied: false
  });
}
for (const patchText of [undefined, "", "private patch text must not enter the receipt"]) {
  const archiveOptions = [];
  const nativeInputs = [];
  const conversion = await load(valid("linux"), {
    Archive: class {
      async inspect() { return { selectedBytes: 0 }; }
      async conversionInput() { return { outputName: "app.elf" }; }
      async close() {}
    },
    native: { Convert(input) { nativeInputs.push(input); return { ok: true }; } },
    async packageArchive(_archive, _converted, _name, _libraries, _destination, _report, _directory, options) {
      archiveOptions.push(options);
    }
  });
  await conversion.self.onmessage({ data: { type: "inspect", inputs: [{ name: "private source.zip" }] } });
  const patchFile = patchText === undefined ? undefined : {
    name: "private patch.toml",
    size: new TextEncoder().encode(patchText).length,
    async arrayBuffer() { return new TextEncoder().encode(patchText).buffer; }
  };
  await conversion.self.onmessage({ data: { type: "convert", target: "linux", mode: "memory", patchFile } });
  const complete = conversion.progress.find(item => item.type === "complete");
  assert.ok(complete, JSON.stringify(conversion.progress));
  assert.equal(archiveOptions.length, 1);
  assert.equal(archiveOptions[0].receipt.patchSupplied, patchText !== undefined);
  assert.equal(Object.hasOwn(archiveOptions[0].receipt, "patch"), false);
  assert.equal(Object.hasOwn(archiveOptions[0].receipt, "patchFile"), false);
  assert.doesNotMatch(JSON.stringify(archiveOptions[0].receipt), /private patch|private source/u);
  assert.equal(nativeInputs[0].patch, patchText);
}
{
  const archiveOptions = [];
  const conversion = await load(valid("linux"), {
    Archive: class {
      async inspect() { return { selectedBytes: 0 }; }
      async conversionInput() { return { outputName: "app.elf" }; }
      async close() {}
    },
    native: { Convert() { return { ok: true }; } },
    async packageArchive(_archive, _converted, _name, _libraries, _destination, _report, _directory, options) {
      archiveOptions.push(options);
    }
  });
  await conversion.self.onmessage({ data: { type: "inspect", inputs: [{ name: "private source.zip" }] } });
  await conversion.self.onmessage({ data: { type: "convert", target: "linux", mode: "memory", patchFile: {
    name: "private patch.toml", size: 10, async arrayBuffer() { throw new Error("read failed"); }
  } } });
  assert.equal(conversion.progress.some(item => item.type === "complete"), false);
  assert.equal(archiveOptions.length, 0);
}
{
  let closes = 0;
  const inspection = await load(valid("linux"), { Archive: class {
    async inspect() { throw new Error("bad input"); }
    async close() { closes++; throw new Error("close failed"); }
  } });
  await inspection.self.onmessage({ data: { type: "inspect", locale: "en", inputs: [{ name: "broken.zip" }] } });
  const errors = inspection.progress.filter(item => item.type === "error");
  assert.equal(errors.length, 1);
  assert.equal(errors[0].message, translate("en", "errorPrefixed", {
    name: "broken.zip",
    message: `bad input\n${translate("en", "archiveCloseFailed", { message: "close failed" })}`
  }));
  assert.equal(closes, 1);
}
for (const primaryError of ["conversion failed", null]) {
  let closes = 0;
  const archiveOptions = [];
  const conversion = await load(valid("linux"), {
    Archive: class {
      async inspect() { return { selectedBytes: 0 }; }
      async conversionInput() {
        if (primaryError) throw new Error(primaryError);
        return { outputName: "app.elf" };
      }
      async close() { closes++; throw new Error("close failed"); }
    },
    native: { Convert() { return { ok: true }; } },
    async packageArchive(_archive, _converted, _name, _libraries, _destination, _report, _directory, options) {
      archiveOptions.push(options);
    }
  });
  await conversion.self.onmessage({ data: { type: "inspect", inputs: [{ name: "broken.zip" }] } });
  await conversion.self.onmessage({ data: { type: "convert", target: "linux", mode: "memory" } });
  const errors = conversion.progress.filter(item => item.type === "error");
  assert.equal(errors.length, 1);
  const message = primaryError
    ? `${primaryError}\n${translate("en", "archiveCloseFailed", { message: "close failed" })}`
    : translate("en", "archiveCloseFailed", { message: "close failed" });
  assert.equal(errors[0].message, translate("en", "errorPrefixed", { name: "broken.zip", message }));
  assert.equal(conversion.progress.some(item => item.type === "complete"), false);
  assert.equal(closes, 1);
  assert.equal(archiveOptions.length, primaryError ? 0 : 1);
}
{
  let closes = 0;
  const conversion = await load(valid("linux"), {
    Archive: class {
      async inspect() { return { selectedBytes: 0 }; }
      async conversionInput() { return { outputName: "app.elf" }; }
      async close() { closes++; }
    },
    native: { Convert() { return { ok: true }; } }
  });
  await conversion.self.onmessage({ data: { type: "inspect", inputs: [{ name: "app.zip" }] } });
  await conversion.self.onmessage({ data: { type: "convert", target: "linux", mode: "memory" } });
  assert.equal(conversion.progress.filter(item => item.type === "complete").length, 1);
  assert.equal(conversion.progress.some(item => item.type === "error"), false);
  assert.equal(closes, 1);
}
const batchFolders = [];
const batchResult = await load(valid("linux"), {
  Archive: class {
    async inspect() { return { selectedBytes: 0, windowsSelectedBytes: 0 }; }
    async conversionInput() { return { outputName: "app.elf", selectedBytes: 0 }; }
    async close() {}
  },
  native: { Convert() { return { ok: true }; } },
  async packageArchive(_archive, _converted, _name, _libraries, _destination, _report, _directory, options) {
    batchFolders.push(options.prefix);
  }
});
const batchInputs = [{ name: "game.zip" }, { name: "game.zip" }, { name: "...zip" }];
await batchResult.self.onmessage({ data: { type: "inspect", locale: "en", inputs: batchInputs } });
await batchResult.self.onmessage({ data: { type: "convert", locale: "en", target: "linux", mode: "memory" } });
const batchComplete = batchResult.progress.find(item => item.type === "complete");
assert.deepEqual(batchFolders, ["01-game/", "02-game/", "03-app/"]);
assert.deepEqual(JSON.parse(JSON.stringify(batchComplete.outputFolders)), [
  { inputName: "game.zip", folderName: "01-game" },
  { inputName: "game.zip", folderName: "02-game" },
  { inputName: "...zip", folderName: "03-app" }
]);
let validCount = 0;
for (const target of ["linux", "windows"]) {
  for (const rateLimit of [false, true]) {
    const release = valid(target);
    const { api, requests, progress } = await load(release, { rateLimit });
    const downloaded = await api.downloadLibraries(target);
    assert.equal(downloaded.expandedBytes, 100);
    assert.deepEqual(new Uint8Array(await downloaded.file.arrayBuffer()), bytes);
    assert.equal(requests.at(-1), release.platforms[target].path);
    assert(progress.some(event => event.phaseKey === "phaseDownloadingLibraries"));
    validCount++;
  }
}
const throttleResponse = new Response(null, {
  status: 403, headers: { "x-ratelimit-remaining": "57", "retry-after": "60" }
});
const secondary = await load(valid("linux"), { latestResponse: throttleResponse });
const published = await secondary.api.downloadLibraries("linux");
assert.deepEqual(new Uint8Array(await published.file.arrayBuffer()), bytes);
assert.deepEqual(secondary.requests, [
  "./release.json", "https://api.github.com/repos/boykopovar/AnyPS5/releases/latest", valid("linux").platforms.linux.path
]);
const corruptDuringThrottle = await load(valid("linux"), { latestResponse: throttleResponse, contents: new Uint8Array([3, 2, 1]) });
await assert.rejects(corruptDuringThrottle.api.downloadLibraries("linux"), /checksum mismatch/);
const denied = await load(valid("linux"), { latestResponse: new Response(null, {
  status: 403, headers: { "x-ratelimit-remaining": "57" }
}) });
await assert.rejects(denied.api.downloadLibraries("linux"), /Cannot verify the latest release \(403\)/);
assert.deepEqual(denied.requests, ["./release.json", "https://api.github.com/repos/boykopovar/AnyPS5/releases/latest"]);
const corrupt = await load(valid("linux"), { contents: new Uint8Array([3, 2, 1]) });
await assert.rejects(corrupt.api.downloadLibraries("linux"), /checksum mismatch/);
const readerStats = { cancelled: false, released: false };
const unevenChunks = await load(valid("linux"), { readerChunks: [new Uint8Array([1]), new Uint8Array([2, 3]), new Uint8Array()], readerStats });
const unevenDownload = await unevenChunks.api.downloadLibraries("linux");
assert.deepEqual(new Uint8Array(await unevenDownload.file.arrayBuffer()), bytes);
assert.equal(readerStats.cancelled, false);
assert.equal(readerStats.released, true);
assert.equal(unevenChunks.progress.some(event => event.completed === 3 && event.total === 3), true);
for (const [chunks, expectedError] of [
  [[new Uint8Array([1, 2, 3, 4])], /download is incomplete/],
  [[new Uint8Array([1, 2])], /download is incomplete/]
]) {
  const stats = { cancelled: false, released: false };
  const failedDownload = await load(valid("linux"), { readerChunks: chunks, readerStats: stats });
  await assert.rejects(failedDownload.api.downloadLibraries("linux"), expectedError);
  assert.equal(stats.cancelled, true);
  assert.equal(stats.released, true);
}
const oversized = await load(valid("linux"), { contents: new Uint8Array([1, 2, 3, 4]), keepOpen: true });
await assert.rejects(oversized.api.downloadLibraries("linux"), /download is incomplete/);
assert.equal(oversized.cancelled(), true);
const noBody = await load(valid("linux"), { noBody: true });
await assert.rejects(noBody.api.downloadLibraries("linux"), /download is incomplete/);
console.log(JSON.stringify({ invalid: invalid.length + 1, valid: validCount }));
