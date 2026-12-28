import { batchMemoryEstimate, batchOutputDirectory, MEMORY_LIMIT, PATCH_LIMIT } from "./batch.mjs";
import { Archive, CONVERSION_LIMIT, createPackageWriter, loadRelinker, packageArchive } from "./archive.mjs";
import { translate } from "./i18n.mjs";
import { releaseAsset } from "./release-manifest.mjs";

let archive;
let inputs = [];
let summaries = [];
let busy = false;
let pendingWrite;
let lastReport = 0;
let lastPhase = "";

function report(event) {
  const phase = event.phaseKey ?? event.phase ?? String(event.stage);
  const now = performance.now();
  if (!event.message && phase === lastPhase && event.completed !== event.total && now - lastReport < 80) return;
  lastReport = now;
  lastPhase = phase;
  self.postMessage({ type: "progress", ...event });
}

function reportFor(item, index) {
  let started = false;
  return event => {
    if (!started) {
      lastReport = 0;
      lastPhase = "";
      started = true;
    }
    report({ ...event, appIndex: index, appCount: inputs.length, appName: item.name });
  };
}

function errorText(error) {
  return error && typeof error.message === "string" ? error.message : String(error);
}

function localFailureText(error, locale) {
  return error?.name === "TypeError"
    ? translate(locale, "converterFailure", { message: errorText(error) })
    : errorText(error);
}

function archiveCloseText(error, locale) {
  return translate(locale, "archiveCloseFailed", { message: errorText(error) });
}

function networkFailure(locale, cause) {
  const error = new Error(translate(locale, "cannotReachReleaseFiles"), { cause });
  error.name = "NetworkFailure";
  return error;
}

async function request(url, options, locale) {
  try { return await fetch(url, options); }
  catch (error) { throw networkFailure(locale, error); }
}

export async function downloadLibraries(target, locale = "en") {
  if (target !== "linux" && target !== "windows") throw new Error(translate(locale, "invalidLibraryTarget"));
  report({ phase: translate(locale, "phaseDownloadingLibraries"), phaseKey: "phaseDownloadingLibraries" });
  const response = await request("./release.json", { cache: "no-cache" }, locale);
  if (!response.ok) throw new Error(translate(locale, "cannotLoadManifest", { status: response.status }));
  const release = await response.json();
  const asset = releaseAsset(release, target);
  if (!asset) throw new Error(translate(locale, "invalidReleaseManifest"));
  const latestResponse = await request("https://api.github.com/repos/boykopovar/AnyPS5/releases/latest", { headers: { Accept: "application/vnd.github+json" } }, locale);
  if (!latestResponse.ok) {
    const rateLimited = latestResponse.status === 429 || (latestResponse.status === 403
      && (latestResponse.headers.get("x-ratelimit-remaining") === "0" || latestResponse.headers.has("retry-after")));
    if (!rateLimited) throw new Error(translate(locale, "cannotVerifyRelease", { status: latestResponse.status }));
    report({ phase: translate(locale, "phaseDownloadingLibraries"), phaseKey: "phaseDownloadingLibraries", message: translate(locale, "rateLimited") });
  } else {
    const latest = await latestResponse.json();
    if (latest.tag_name !== release.tag) throw new Error(translate(locale, "releasePublishing"));
  }
  const download = await request(asset.path, undefined, locale);
  if (!download.ok) throw new Error(translate(locale, "cannotDownloadLibraries", { status: download.status }));
  if (!download.body) throw new Error(translate(locale, "incompleteDownload"));
  const reader = download.body.getReader();
  const chunks = [];
  let size = 0;
  try {
    for (;;) {
      let next;
      try { next = await reader.read(); }
      catch (error) { throw networkFailure(locale, error); }
      const { value, done } = next;
      if (done) break;
      size += value.byteLength;
      if (size > asset.size) throw new Error(translate(locale, "incompleteDownload"));
      report({ phase: translate(locale, "phaseDownloadingLibraries"), phaseKey: "phaseDownloadingLibraries", completed: size, total: asset.size });
      chunks.push(value);
    }
    if (size !== asset.size) throw new Error(translate(locale, "incompleteDownload"));
  } catch (error) {
    await reader.cancel(error).catch(() => {});
    throw error;
  } finally {
    reader.releaseLock();
  }
  const bytes = new Uint8Array(size);
  let offset = 0;
  for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.byteLength; }
  const digest = [...new Uint8Array(await crypto.subtle.digest("SHA-256", bytes))].map(byte => byte.toString(16).padStart(2, "0")).join("");
  if (digest !== asset.sha256) throw new Error(translate(locale, "checksumMismatch"));
  const revision = typeof release.revision === "string" && release.revision.length === 40
    && /^[0-9a-f]{40}$/u.test(release.revision) ? release.revision : null;
  return { file: new Blob([bytes]), release, revision, expandedBytes: asset.expandedBytes };
}

async function convertInput(item, index, native, libraries, data, destination, directory, writer, locale) {
  const current = archive ?? new Archive(item.files ?? item.file, locale);
  archive = null;
  let result;
  let failure;
  try {
    const itemReport = reportFor(item, index);
    if (inputs.length > 1) await current.inspect(itemReport);
    const input = await current.conversionInput(data.target, data.toIntel, itemReport);
    if (data.mode === "memory" && summaries[index].pendingSelf) {
      const summary = summaries[index];
      const key = data.target === "windows" ? "windowsSelectedBytes" : "selectedBytes";
      const measured = { ...summary, [key]: input.selectedBytes };
      data.memoryBytes += batchMemoryEstimate([measured], data.target, 0, locale) - batchMemoryEstimate([summary], data.target, 0, locale);
      if (data.memoryBytes > MEMORY_LIMIT) throw new Error(translate(locale, "memoryBudgetExceeded"));
    }
    if (data.patch !== undefined) input.patch = data.patch;
    const patchSupplied = input.patch !== undefined;
    const converted = native.Convert(input, itemReport);
    if (!converted.ok) throw new Error(converted.error);
    const { revision, release: { tag } } = libraries;
    const receipt = { version: 1, release: { tag, revision }, target: data.target, toIntel: Boolean(data.toIntel), patchSupplied };
    const outputFolder = inputs.length > 1 ? batchOutputDirectory(item.name, index, locale) : null;
    const options = outputFolder
      ? { prefix: `${outputFolder}/`, writer, receipt, expandedLibraryBytes: libraries.expandedBytes }
      : { receipt, expandedLibraryBytes: libraries.expandedBytes };
    await packageArchive(current, converted, input.outputName, libraries.file, destination, itemReport, directory, options, locale);
    result = { outputName: input.outputName, outputFolder };
  } catch (error) {
    failure = error;
  }
  let closeFailure;
  try { await current.close(); }
  catch (error) { closeFailure = error; }
  if (failure || closeFailure) {
    const message = [failure && localFailureText(failure, locale), closeFailure && archiveCloseText(closeFailure, locale)].filter(Boolean).join("\n");
    throw new Error(translate(locale, "errorPrefixed", { name: item.name, message }));
  }
  return result;
}

self.onmessage = async ({ data }) => {
  if (data.type === "written") {
    if (!pendingWrite) return;
    const resolve = pendingWrite;
    pendingWrite = null;
    resolve();
    return;
  }
  if (busy) return;
  busy = true;
  const locale = data.locale ?? "en";
  try {
    if (data.type === "inspect") {
      if (archive) await archive.close();
      archive = null;
      inputs = data.inputs ?? [{ name: data.file?.name ?? "selected app", file: data.file, files: data.files }];
      if (!inputs.length) throw new Error(translate(locale, "chooseAtLeastOne"));
      summaries = [];
      for (let index = 0; index < inputs.length; index++) {
        const item = inputs[index];
        const current = new Archive(item.files ?? item.file, locale);
        let keepOpen = false;
        let failure;
        try {
          const summary = await current.inspect(reportFor(item, index));
          summaries.push(summary);
          self.postMessage({ type: "inspected", index, count: inputs.length, name: item.name, summary });
        } catch (error) {
          failure = error?.name === "TypeError"
            ? new Error(translate(locale, "converterFailure", { message: errorText(error) }))
            : error;
        }
        if (!failure && inputs.length === 1) {
          archive = current;
          keepOpen = true;
        }
        let closeFailure;
        if (!keepOpen) {
          try { await current.close(); }
          catch (error) { closeFailure = error; }
        }
        if (failure || closeFailure) {
          const parts = [failure && errorText(failure), closeFailure && archiveCloseText(closeFailure, locale)].filter(Boolean);
          const message = parts.join("\n");
          throw new Error(inputs.length > 1 || closeFailure
            ? translate(locale, "errorPrefixed", { name: item.name, message })
            : message);
        }
      }
      self.postMessage({ type: "inspection-complete", count: inputs.length });
    } else if (data.type === "convert") {
      if (data.target !== "linux" && data.target !== "windows") throw new Error(translate(locale, "unsupportedTarget", { target: data.target }));
      if (!["memory", "zip", "disk"].includes(data.mode)) throw new Error(translate(locale, "unknownSaveMode"));
      if (data.target === "windows" && data.mode === "disk") throw new Error(translate(locale, "windowsFolderUnavailable"));
      if (!inputs.length || summaries.length !== inputs.length) throw new Error(translate(locale, "inspectBeforeConvert"));
      if (inputs.length > 1 && data.mode === "disk") throw new Error(translate(locale, "batchRequiresZip"));
      if (data.patchFile !== undefined) {
        if (inputs.length !== 1) throw new Error(translate(locale, "patchRequiresSingleApp"));
        if (data.patchFile.size > PATCH_LIMIT) throw new Error(translate(locale, "patchTooLarge"));
        try {
          data.patch = new TextDecoder("utf-8", { fatal: true }).decode(await data.patchFile.arrayBuffer());
        } catch {
          throw new Error(translate(locale, "patchReadError"));
        }
      }
      for (const summary of summaries) {
        const selectedBytes = data.target === "windows" ? summary.windowsSelectedBytes : summary.selectedBytes;
        if (data.target === "windows" && summary.windowsIconTooLarge) throw new Error(translate(locale, "iconTooLargeHint"));
        if (selectedBytes > CONVERSION_LIMIT) throw new Error(translate(locale, "selectedTooLarge", { target: data.target }));
      }
      const libraries = await downloadLibraries(data.target, locale);
      self.postMessage({ type: "verified-release", release: { tag: libraries.release.tag, revision: libraries.revision } });
      if (data.mode === "memory") {
        data.memoryBytes = batchMemoryEstimate(summaries, data.target, libraries.expandedBytes, locale);
        if (data.memoryBytes > MEMORY_LIMIT) throw new Error(translate(locale, "memoryBudgetExceeded"));
      }
      report({ phase: translate(locale, "phaseLoadingConverter"), phaseKey: "phaseLoadingConverter" });
      const native = await loadRelinker();
      const chunks = [];
      let size = 0;
      let outputName = "anyps5-apps";
      const outputFolders = [];
      const send = (event, transfer = []) => new Promise(resolve => {
        pendingWrite = resolve;
        self.postMessage(event, transfer);
      });
      if (data.mode === "disk") {
        const destination = {
          directory: name => send({ type: "directory", name }),
          async file(name) {
            await send({ type: "open-file", name });
            return new WritableStream({
              async write(chunk) {
                size += chunk.byteLength;
                const bytes = chunk.slice();
                await send({ type: "write", bytes }, [bytes.buffer]);
              },
              close: () => send({ type: "close-file" })
            });
          }
        };
        const result = await convertInput(inputs[0], 0, native, libraries, data, destination, true, undefined, locale);
        outputName = result.outputName;
        if (result.outputFolder) outputFolders.push({ inputName: inputs[0].name, folderName: result.outputFolder });
      } else {
        const destination = new WritableStream({
          async write(chunk) {
            size += chunk.byteLength;
            if (data.mode === "zip") {
              const bytes = chunk.slice();
              await send({ type: "write", bytes }, [bytes.buffer]);
              return;
            }
            if (size > MEMORY_LIMIT) throw new Error(translate(locale, "compressedTooLarge"));
            chunks.push(chunk.slice());
          }
        });
        const writer = inputs.length > 1 ? createPackageWriter(destination) : null;
        for (let index = 0; index < inputs.length; index++) {
          const result = await convertInput(inputs[index], index, native, libraries, data, destination, false, writer, locale);
          if (result.outputFolder) outputFolders.push({ inputName: inputs[index].name, folderName: result.outputFolder });
          if (inputs.length === 1) outputName = result.outputName;
        }
        if (writer) await writer.close();
        await destination.close();
      }
      self.postMessage({ type: "complete", mode: data.mode, blob: data.mode === "memory" ? new Blob(chunks, { type: "application/zip" }) : null, outputName, outputFolders, size, release: libraries.release.tag, revision: libraries.revision, apps: inputs.length });
      inputs = [];
      summaries = [];
    } else throw new Error(translate(locale, "unknownWorkerRequest"));
  } catch (error) {
    const message = error?.name === "NetworkFailure" ? translate(locale, "cannotReachReleaseFiles")
      : error?.name === "TypeError" ? translate(locale, "converterFailure", { message: errorText(error) })
      : errorText(error);
    self.postMessage({ type: "error", message });
  } finally {
    busy = false;
  }
};
