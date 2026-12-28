import { abortAndDiscardOutput, OutputDirectoryTransaction } from "./output-directory.mjs";
import { batchMemoryEstimate, CONVERSION_LIMIT, MEMORY_LIMIT, memoryEstimate, PATCH_LIMIT } from "./batch.mjs";
import { FAILURE_LOG_TAIL, failureReport } from "./failure-report.mjs";
import { apply, current, locales, pluralCount, set as setLocale, translate } from "./i18n.mjs";
import { releaseAsset, validReleaseInfo } from "./release-manifest.mjs";

const $ = id => document.getElementById(id);
let locale = current();
apply(locale);
let releaseRequest;
let releaseFailure;
let releaseVersion = 0;
let worker;
let selectedInputs = [];
let summaries = [];
let inspectionWarnings = [];
let inspectionComplete = false;
let working = false;
let failing = false;
let sink;
let sinkName = null;
let sinkErrorName = null;
let outputDirectory;
let outputTransaction;
let downloadUrl;
let completedResult;
let patchRead;
let conversionSettings;
const failureDownloadUrls = new Map();
let logs = [];
let omittedLogLines = 0;
let cleanupWarnings = [];
let release;
let verifiedRelease;
let progressState = null;
const canSaveZip = typeof window.showSaveFilePicker === "function" && window.isSecureContext;
const folderLocks = window.navigator?.locks;
const canStream = typeof window.showDirectoryPicker === "function" && typeof folderLocks?.request === "function" && window.isSecureContext;
const canChooseFolder = "webkitdirectory" in $("folder");
const supported = window.isSecureContext && window.Worker && window.WebAssembly && window.ReadableStream && window.WritableStream && window.crypto?.subtle;
$("save").querySelector('[value="disk"]').disabled = !canStream;
$("save").querySelector('[value="zip"]').disabled = !canSaveZip;
$("save").value = canSaveZip ? "zip" : "memory";

function bytes(value) {
  if (value < 1024) return `${value} B`;
  const unit = value >= 1024 ** 3 ? 3 : value >= 1024 ** 2 ? 2 : 1;
  return `${(value / 1024 ** unit).toFixed(1)} ${["B", "KiB", "MiB", "GiB"][unit]}`;
}

const MAX_ZIP_STEM_BYTES = 80;
const FAILURE_REPORT_URL_LIFETIME = 30000;

function inputStem(input) {
  return input.files ? input.name : input.name.replace(/\.zip$/iu, "");
}

function zipFilename(inputs, target) {
  if (inputs.length > 1) return `anyps5-${target}-apps.zip`;
  const encoder = new TextEncoder();
  let bytes = 0;
  let stem = "";
  for (const character of inputStem(inputs[0])) {
    bytes += encoder.encode(character).byteLength;
    if (bytes > MAX_ZIP_STEM_BYTES) break;
    stem += character;
  }
  return `${stem}-${target}.zip`;
}

function sum(values) {
  let total = 0;
  for (const value of values) {
    if (!Number.isSafeInteger(value) || value < 0 || total > Number.MAX_SAFE_INTEGER - value) return null;
    total += value;
  }
  return total;
}

function updateLocaleLabels() {
  const fallback = $("folder-fallback");
  fallback.hidden = canChooseFolder;
  if (canChooseFolder) {
    $("choose").removeAttribute("aria-describedby");
  } else {
    const message = translate(locale, "folderUnsupported");
    fallback.textContent = message;
    $("choose-folder").title = message;
    $("choose").setAttribute("aria-describedby", "folder-fallback");
  }
}

function itemBlockingReasons(summary, target) {
  const reasons = [];
  const selectedBytes = target === "windows" ? summary.windowsSelectedBytes : summary.selectedBytes;
  if (target === "windows" && summary.windowsIconTooLarge) reasons.push({ key: "iconTooLargeHint" });
  if (selectedBytes > CONVERSION_LIMIT) reasons.push({ key: "conversionTooLargeHint", values: { target } });
  return reasons;
}

function renderSelection(target = document.querySelector('input[name="target"]:checked').value, blockers = summaries.map(summary => itemBlockingReasons(summary, target))) {
  const multi = selectedInputs.length > 1;
  const nameCounts = new Map();
  for (const input of selectedInputs) nameCounts.set(input.name, (nameCounts.get(input.name) ?? 0) + 1);
  const inputLabel = (input, index) => nameCounts.get(input.name) > 1
    ? translate(locale, "appRowLabel", { name: input.name, index: index + 1 })
    : input.name;
  $("archive-name").textContent = multi ? translate(locale, "batchArchiveName", { count: selectedInputs.length }) : selectedInputs[0].name;
  $("app-list").replaceChildren(...selectedInputs.map((input, index) => {
    const item = document.createElement("li");
    const name = document.createElement("strong");
    name.textContent = inputLabel(input, index);
    const details = document.createElement("span");
    const summary = summaries[index];
    details.textContent = translate(locale, "appListDetails", {
      fileCount: pluralCount(locale, "file", summary.files),
      size: bytes(summary.totalBytes),
      moduleCount: (summary.pendingModules ? "≥ " : "") + pluralCount(locale, "module", summary.modules),
      selected: (summary.pendingSelf ? "≥ " : "") + bytes(target === "windows" ? summary.windowsSelectedBytes : summary.selectedBytes)
    });
    if (summary.root) details.textContent += translate(locale, "archiveInfoRoot", { root: summary.root });
    item.append(name, details);
    if (blockers[index].length) {
      const reason = document.createElement("span");
      reason.className = "app-blocker";
      reason.textContent = blockers[index].map(({ key, values }) => translate(locale, key, values)).join(" · ");
      item.append(reason);
    }
    return item;
  }));
  $("app-list").hidden = !multi;
}

const isWindowsIconWarning = ({ key }) => key === "warnIconMissing" || key === "warnSceSysMissing";

function warningsFor(target) {
  return target === "windows" ? inspectionWarnings : inspectionWarnings.filter(warning => !isWindowsIconWarning(warning));
}

function renderWarnings(target = document.querySelector('input[name="target"]:checked').value) {
  const nameCounts = new Map();
  for (const input of selectedInputs) nameCounts.set(input.name, (nameCounts.get(input.name) ?? 0) + 1);
  const items = warningsFor(target).map(({ name, index, key, values }) => {
    const item = document.createElement("li");
    const message = translate(locale, key, values);
    const label = name !== null && nameCounts.get(name) > 1
      ? translate(locale, "appRowLabel", { name, index: index + 1 })
      : name;
    item.textContent = label === null ? message : translate(locale, "warningPrefixed", { name: label, message });
    return item;
  });
  $("warning-list").replaceChildren(...items);
  $("warnings").hidden = items.length === 0;
}

function update() {
  const target = document.querySelector('input[name="target"]:checked').value;
  const multi = selectedInputs.length > 1;
  const inspected = inspectionComplete && summaries.length === selectedInputs.length;
  const selectedAsset = releaseAsset(release, target);
  const invalidTargetAsset = Boolean(release && !selectedAsset);
  const blockers = inspected ? summaries.map(summary => itemBlockingReasons(summary, target)) : [];
  if (inspected) renderSelection(target, blockers);
  $("patch-options").hidden = !inspected || multi;
  $("patch").disabled = working || !inspected || multi;
  $("remove-patch").hidden = !inspected || multi || !$("patch").files?.length;
  $("remove-patch").disabled = $("patch").disabled;
  const folderBlocked = $("save").value === "disk" && (target === "windows" || multi);
  const folderOption = $("save").querySelector('[value="disk"]');
  folderOption.disabled = !canStream || target === "windows" || multi;
  folderOption.textContent = target === "windows" ? translate(locale, "saveFolderWindowsBlocked") : multi ? translate(locale, "saveFolderBatchBlocked") : translate(locale, "saveOptionDisk");
  const patch = inspected && !multi && $("patch").files?.[0];
  $("patch-active").hidden = !patch;
  $("patch-active").textContent = patch ? patch.name : "";
  const libraryBytes = selectedAsset?.expandedBytes;
  const minimum = inspected && summaries.some(summary => summary.pendingSelf) ? "≥ " : "";
  const selectedBytes = inspected ? sum(summaries.map(summary => target === "windows" ? summary.windowsSelectedBytes : summary.selectedBytes)) : null;
  const conversionTooLarge = blockers.some(reasons => reasons.some(reason => reason.key === "conversionTooLargeHint"));
  const iconTooLarge = blockers.some(reasons => reasons.some(reason => reason.key === "iconTooLargeHint"));
  const conversionBlocked = conversionTooLarge || iconTooLarge;
  let estimate = null;
  let estimateOverflow = false;
  if (libraryBytes !== undefined) {
    try {
      estimate = inspected
        ? batchMemoryEstimate(summaries, target, libraryBytes, locale)
        : memoryEstimate(0, 0, libraryBytes, 0, locale);
    }
    catch (error) {
      if (!(error instanceof Error) || error.message !== translate(locale, "unsupportedFileSize")) throw error;
      estimateOverflow = true;
    }
  }
  const tooLarge = estimateOverflow || (estimate !== null && estimate > MEMORY_LIMIT);
  $("save").querySelector('[value="memory"]').disabled = Boolean(tooLarge);
  const memoryBlocked = $("save").value === "memory" && tooLarge;
  if (inspected) {
    const totalFiles = sum(summaries.map(summary => summary.files));
    const totalBytes = sum(summaries.map(summary => summary.totalBytes));
    const modules = sum(summaries.map(summary => summary.modules));
    const moduleMinimum = summaries.some(summary => summary.pendingModules) ? "≥ " : "";
    const sizeText = value => value === null ? translate(locale, "sizeOutOfRange") : bytes(value);
    const countText = (value, noun) => value === null ? translate(locale, "countOutOfRange") : pluralCount(locale, noun, value);
    $("archive-info").textContent = multi
      ? translate(locale, "archiveInfoBatch", { count: selectedInputs.length, fileCount: countText(totalFiles, "file"), size: sizeText(totalBytes), moduleCount: moduleMinimum + countText(modules, "module"), selected: minimum + sizeText(selectedBytes), target })
      : translate(locale, "archiveInfoSingle", { fileCount: pluralCount(locale, "file", summaries[0].files), size: bytes(summaries[0].totalBytes), moduleCount: moduleMinimum + pluralCount(locale, "module", summaries[0].modules), selected: minimum + sizeText(selectedBytes), target })
        + (summaries[0].root ? translate(locale, "archiveInfoRoot", { root: summaries[0].root }) : "");
  }
  $("save-note").textContent = multi
    ? $("save").value === "memory" ? translate(locale, "saveNoteBatchMemory") : translate(locale, "saveNoteBatchZip")
    : $("save").value === "disk" ? translate(locale, "saveNoteDisk") : $("save").value === "zip" ? translate(locale, "saveNoteZip") : translate(locale, "saveNoteDefault");
  if (inspected && estimate !== null) {
    $("save-note").textContent += " " + translate(locale, "downloadEstimate", { size: minimum + bytes(estimate), limit: bytes(MEMORY_LIMIT) });
    if (tooLarge && !memoryBlocked && !folderBlocked && !conversionBlocked) {
      $("save-note").textContent += " " + translate(locale, "directRecommended");
    }
  }
  $("browser-note").hidden = supported && canStream && canSaveZip && !memoryBlocked && !folderBlocked && !conversionBlocked;
  $("browser-note").textContent = !supported ? translate(locale, "browserUnsupported")
    : folderBlocked && multi ? translate(locale, "browserFolderBlockedBatch")
    : folderBlocked ? translate(locale, "browserFolderBlockedWindows")
    : iconTooLarge ? translate(locale, "iconTooLargeHint")
    : conversionTooLarge ? translate(locale, "conversionTooLargeHint", { target })
    : estimateOverflow ? translate(locale, "estimateOverflow")
    : tooLarge ? translate(locale, "memoryBlockedHint")
    : translate(locale, "browserDefault");
  const needsAcknowledgement = inspected && warningsFor(target).length > 0 && !$("acknowledge").checked;
  $("convert").disabled = !supported || working || patchRead?.pending || !inspected || !selectedAsset || conversionBlocked || memoryBlocked || folderBlocked || needsAcknowledgement;
  $("ready-note").textContent = inspected
    ? (folderBlocked && multi ? translate(locale, "readyFolderBlockedBatch")
      : folderBlocked ? translate(locale, "readyFolderBlockedWindows")
      : iconTooLarge ? translate(locale, "iconTooLargeHint")
      : conversionTooLarge ? translate(locale, "conversionTooLargeHint", { target })
      : memoryBlocked ? translate(locale, "readyMemoryRequired")
      : release && needsAcknowledgement ? translate(locale, "readyWarnings")
      : patchRead?.pending && patchRead.source === patch ? translate(locale, "readyReadingPatch", { name: patch.name })
      : release ? translate(locale, "readyLibraries", { tag: release.tag, mode: multi ? translate(locale, "readyModeBatch") : $("save").value === "disk" ? translate(locale, "readyModeDisk") : translate(locale, "readyModeZip") })
      : translate(locale, "readyLoading"))
    : translate(locale, "readyChooseInput");
  $("release-failure").hidden = !inspected || (!releaseFailure && !invalidTargetAsset);
  $("release-message").textContent = inspected
    ? releaseFailure ? messageText(releaseFailure) : invalidTargetAsset ? translate(locale, "invalidReleaseInfo") : ""
    : "";
  $("ready-note").hidden = !$("release-failure").hidden;
  renderProgress();
  renderLogOmissions();
  renderError();
}

function progressPhase({ phaseKey, phase, stage, appCount, appIndex }) {
  const text = phaseKey ? translate(locale, phaseKey) : phase ?? translate(locale, `stage${stage}`);
  return appCount > 1 ? translate(locale, "appProgress", { index: appIndex + 1, count: appCount, phase: text }) : text;
}

function clearProgress() {
  progressState = null;
  $("phase").textContent = "";
  $("current-file").textContent = "";
  $("percent").textContent = "";
  $("progress").removeAttribute("value");
}

function renderProgress() {
  if (!progressState) return;
  const { fileKey, fileValues } = progressState;
  const phase = progressPhase(progressState);
  if ($("phase").textContent !== phase) $("phase").textContent = phase;
  if (fileKey) $("current-file").textContent = translate(locale, fileKey, fileValues);
}

function renderLogOmissions() {
  const note = $("log-omitted");
  note.hidden = omittedLogLines === 0;
  note.textContent = omittedLogLines ? translate(locale, "omittedLogLines", { count: omittedLogLines }) : "";
}

function clearLog() {
  logs = [];
  omittedLogLines = 0;
  $("log").textContent = "";
  renderLogOmissions();
}

function lock(value) {
  for (const id of ["choose", "choose-folder", "change", "target", "save", "intel"]) $(id).disabled = value || !supported || (id === "choose-folder" && !canChooseFolder);
}

let errorState = null;

function messageText(value) {
  if (typeof value === "function") return value();
  if (value instanceof Error) return value.localized ? value.localized() : value.message;
  return value;
}

function localizedError(render) {
  const error = new Error(render());
  Object.defineProperty(error, "localized", { value: render, enumerable: false });
  return error;
}

function outputFileError(name, error) {
  const message = error instanceof Error ? error.message : String(error);
  return localizedError(() => translate(locale, "cannotWriteFile", { name, message }));
}

function releaseFailureDownloadUrls() {
  for (const [url, timer] of failureDownloadUrls) {
    clearTimeout(timer);
    URL.revokeObjectURL(url);
  }
  failureDownloadUrls.clear();
}

function renderError() {
  const error = $("error");
  if (!errorState || error.hidden || errorState.renderedLocale === locale) return;
  const message = [messageText(errorState.message), ...errorState.appended.map(entry =>
    entry?.key ? translate(locale, entry.key, entry.values) : messageText(entry)
  )].join("\n");
  const { context, progress } = errorState;
  const phase = progress ? progressPhase(progress) : context.phase;
  const input = progress?.fileKey ? translate(locale, progress.fileKey, progress.fileValues) : context.input;
  const report = failureReport({
    ...context,
    phase,
    input,
    ...context.settings,
    message,
    release: context.verifiedRelease ?? context.release,
    releaseVerified: Boolean(context.verifiedRelease),
    locale
  });
  if (!errorState.view) {
    const headline = document.createTextNode(message);
    const view = { headline };
    if (report === message) error.replaceChildren(headline);
    else {
      const details = document.createElement("details");
      view.summary = document.createElement("summary");
      view.text = document.createElement("pre");
      view.download = document.createElement("button");
      view.download.type = "button";
      view.download.className = "button";
      view.download.onclick = () => {
        const url = URL.createObjectURL(new Blob([view.text.textContent], { type: "text/plain;charset=utf-8" }));
        const anchor = document.createElement("a");
        anchor.href = url;
        anchor.download = "anyps5-failure-report.txt";
        const timer = setTimeout(() => {
          if (failureDownloadUrls.delete(url)) URL.revokeObjectURL(url);
        }, FAILURE_REPORT_URL_LIFETIME);
        failureDownloadUrls.set(url, timer);
        anchor.click();
      };
      details.append(view.summary, view.text, view.download);
      error.replaceChildren(headline, details);
    }
    errorState.view = view;
  }
  const { headline, summary, text } = errorState.view;
  headline.textContent = message;
  if (summary) {
    summary.textContent = translate(locale, "failureDetails");
    text.textContent = report;
    errorState.view.download.textContent = translate(locale, "downloadFailureReport");
  }
  errorState.renderedLocale = locale;
}

function renderCleanupWarnings() {
  const warning = $("cleanup-warning");
  warning.hidden = cleanupWarnings.length === 0;
  warning.textContent = cleanupWarnings.map(({ name, message }) => translate(locale, "discardFolderFailed", { name, message })).join("\n");
}

async function fail(value, { keepInspection = false, patchError = false, input } = {}) {
  if (failing) return;
  releaseFailureDownloadUrls();
  failing = true;
  errorState = {
    worker,
    message: value,
    patchError,
    appended: [],
    progress: progressState,
    context: {
      phase: $("phase").textContent,
      input: input ?? $("current-file").textContent,
      target: document.querySelector('input[name="target"]:checked').value,
      settings: conversionSettings,
      release,
      verifiedRelease,
      log: logs.slice(),
      omittedLogLines
    }
  };
  clearProgress();
  if (keepInspection) {
    $("status").hidden = true;
    $("error").hidden = false;
    $("cancel").hidden = true;
    working = false;
    failing = false;
    lock(false);
    update();
    return;
  }
  releaseVersion++;
  releaseRequest = null;
  worker?.terminate();
  worker = null;
  working = true;
  selectedInputs = [];
  summaries = [];
  inspectionWarnings = [];
  inspectionComplete = false;
  clearLog();
  $("patch").value = "";
  patchRead = undefined;
  const transaction = outputTransaction;
  outputTransaction = null;
  outputDirectory = null;
  if (transaction) {
    $("status").hidden = false;
    $("current-file").textContent = "";
    $("percent").textContent = "";
    $("progress").removeAttribute("value");
    progressState = { phaseKey: "removingOutputFolder" };
    renderProgress();
  }
  const activeSink = sink;
  sink = null;
  sinkName = null;
  sinkErrorName = null;
  errorState.appended = await abortAndDiscardOutput(transaction, activeSink, locale);
  clearProgress();
  $("error").hidden = false;
  $("status").hidden = true;
  delete $("status").dataset.inspectionComplete;
  const restoreFocus = document.activeElement === $("cancel");
  $("cancel").hidden = true;
  $("drop").hidden = false;
  $("selection").hidden = true;
  $("warnings").hidden = true;
  $("app-list").replaceChildren();
  $("file").value = "";
  working = false;
  failing = false;
  lock(false);
  update();
  if (restoreFocus) $("choose").focus();
}

async function onMessage({ data }, currentWorker) {
  if (currentWorker !== worker || failing) return;
  try {
    if (data.type === "progress") {
      if (data.message) {
        const lines = data.message.trim().split(/\r\n|[\r\n]/u);
        if (data.appName) {
          for (let index = 0; index < lines.length; index++) lines[index] = `${data.appName}: ${lines[index]}`;
        }
        omittedLogLines += Math.max(0, logs.length + lines.length - FAILURE_LOG_TAIL);
        logs = logs.concat(lines).slice(-FAILURE_LOG_TAIL);
        $("log").textContent = logs.join("\n");
        renderLogOmissions();
        return;
      }
      progressState = data;
      renderProgress();
      $("current-file").textContent = [data.appName, data.input].filter(Boolean).join(" · ");
      if (Number.isFinite(data.total) && data.total > 0) {
        const percent = Math.min(100, Math.floor(data.completed / data.total * 100));
        $("progress").value = percent;
        $("percent").textContent = `${percent}%`;
      } else {
        $("progress").removeAttribute("value");
        $("percent").textContent = "";
      }
    } else if (data.type === "inspected") {
      summaries[data.index] = data.summary;
    } else if (data.type === "inspection-complete") {
      const restoreFocus = document.activeElement === $("cancel");
      clearProgress();
      inspectionComplete = true;
      working = false;
      $("selection").hidden = false;
      $("drop").hidden = true;
      renderSelection();
      inspectionWarnings = summaries.flatMap((summary, index) => {
        const name = selectedInputs.length > 1 ? selectedInputs[index].name : null;
        return summary.warnings.map(warning => ({ ...warning, name, index }));
      });
      renderWarnings();
      $("status").dataset.inspectionComplete = "";
      $("cancel").hidden = true;
      lock(false);
      update();
      if (restoreFocus) $("change").focus();
    } else if (data.type === "directory" || data.type === "open-file") {
      if (!outputDirectory) throw localizedError(() => translate(locale, "noOutputFolderOpen"));
      const parts = data.name.replace(/\/$/u, "").split("/");
      if (parts.some(part => !part || part === "." || part === ".." || part.includes("\\"))) throw localizedError(() => translate(locale, "invalidOutputPath"));
      const filename = data.type === "open-file" ? parts.pop() : null;
      let parent = outputDirectory;
      for (const part of parts) {
        parent = await parent.getDirectoryHandle(part, { create: true });
        if (currentWorker !== worker) return;
      }
      if (filename) {
        try {
          const handle = await parent.getFileHandle(filename, { create: true });
          if (currentWorker !== worker) return;
          const writable = await handle.createWritable();
          if (currentWorker !== worker) {
            await writable.abort().catch(() => {});
            return;
          }
          sink = writable;
          sinkName = data.name;
          sinkErrorName = data.name;
        } catch (error) {
          throw outputFileError(data.name, error);
        }
      }
      if (currentWorker === worker) currentWorker.postMessage({ type: "written" });
    } else if (data.type === "close-file") {
      if (!sink) throw localizedError(() => translate(locale, "noOutputFileOpen"));
      const activeSink = sink;
      const name = sinkErrorName;
      try { await activeSink.close(); }
      catch (error) { throw outputFileError(name, error); }
      if (currentWorker !== worker) return;
      sink = null;
      sinkName = null;
      sinkErrorName = null;
      currentWorker.postMessage({ type: "written" });
    } else if (data.type === "write") {
      if (!sink) throw localizedError(() => translate(locale, "noOutputFileOpen"));
      const activeSink = sink;
      const name = sinkErrorName;
      try { await activeSink.write(data.bytes); }
      catch (error) { throw outputFileError(name, error); }
      if (currentWorker === worker) currentWorker.postMessage({ type: "written" });
    } else if (data.type === "verified-release") {
      const { tag, revision } = data.release ?? {};
      verifiedRelease = typeof tag === "string" && /^v[0-9A-Za-z][0-9A-Za-z._-]*$/u.test(tag) && !tag.endsWith(".")
        ? { tag, revision: typeof revision === "string" && /^[0-9a-f]{40}$/u.test(revision) ? revision : null }
        : undefined;
    } else if (data.type === "complete") {
      const focusResult = document.activeElement === $("cancel");
      $("cancel").hidden = true;
      let zipName = null;
      if (sink) {
        const activeSink = sink;
        const name = sinkErrorName;
        try { await activeSink.close(); }
        catch (error) { throw outputFileError(name, error); }
        if (currentWorker !== worker) return;
        if (data.mode === "zip") zipName = sinkName;
        sink = null;
        sinkName = null;
        sinkErrorName = null;
      }
      working = false;
      conversionSettings = undefined;
      $("done").hidden = false;
      $("status").hidden = true;
      const { apps, mode, size, release: tag, revision, outputName } = data;
      completedResult = {
        apps, mode, size, tag, revision, outputName, outputFolders: Array.isArray(data.outputFolders) ? data.outputFolders : [], zipName,
        folderName: mode === "disk" ? outputTransaction.name : null,
        target: document.querySelector('input[name="target"]:checked').value
      };
      verifiedRelease = undefined;
      renderResult();
      if (data.blob) {
        downloadUrl = URL.createObjectURL(data.blob);
        $("download").href = downloadUrl;
        $("download").download = zipFilename(selectedInputs, completedResult.target);
        $("download").hidden = false;
      }
      outputDirectory = null;
      outputTransaction?.commit();
      outputTransaction = null;
      $("result-announcement").textContent = translate(locale, "readyToRun") + " " + $("result-info").textContent;
      inspectionWarnings = [];
      $("warning-list").replaceChildren();
      $("warnings").hidden = true;
      $("acknowledge").checked = false;
      selectedInputs = [];
      summaries = [];
      inspectionComplete = false;
      clearProgress();
      clearLog();
      $("patch").value = "";
      patchRead = undefined;
      worker.terminate();
      worker = null;
      lock(false);
      update();
      if (focusResult && (document.activeElement === document.body || document.activeElement === $("cancel"))) {
        $(data.blob ? "download" : "completion").focus();
      }
    } else if (data.type === "error") await fail(data.message);
  } catch (error) {
    if (currentWorker === worker) await fail(error);
  }
}

function renderResult() {
  if (!completedResult || $("done").hidden) return;
  const { apps, mode, size, tag, revision, outputName, outputFolders, folderName, zipName, target } = completedResult;
  const unit = mode === "disk" ? translate(locale, "resultUnitFiles") : "ZIP";
  const values = { apps, size: bytes(size), unit, release: revision ? tag + " (" + revision + ")" : tag, outputName };
  let info = translate(locale, apps > 1 ? "resultInfoBatch" : "resultInfoSingle", values);
  if (mode === "zip") {
    info += zipName
      ? translate(locale, "resultZipSavedAs", { name: zipName })
      : translate(locale, "resultZipSavedToDisk");
  } else if (mode === "disk") {
    info += translate(locale, "resultSavedIn", { name: folderName });
    if (target === "linux") info += translate(locale, "resultLinuxChmod", { name: outputName });
  }
  $("result-info").textContent = (target === "windows" ? "Windows" : "Linux") + " · " + info;
  const folders = Array.isArray(outputFolders) ? outputFolders : [];
  const folderList = $("result-folders-list");
  folderList.replaceChildren();
  for (const folder of folders) {
    const item = document.createElement("li");
    item.textContent = `${folder.inputName} → ${folder.folderName}`;
    folderList.append(item);
  }
  $("result-folders-summary").textContent = translate(locale, "resultOutputFolders", { apps: folders.length });
  $("result-folders").hidden = folders.length === 0;
  let note = translate(locale, apps > 1 ? "resultNoteBatch" : "resultNoteSingle");
  if (apps > 1 && target === "linux") note += " " + translate(locale, "resultNoteBatchLinux");
  $("result-note").textContent = note;
  $("result-note").hidden = mode === "disk";
}

async function selectInputs(inputs) {
  if (working || !supported || !inputs.length) return;
  conversionSettings = undefined;
  const isFolder = input => Boolean(input.files || input.folder);
  const unsupported = inputs.filter(input => !isFolder(input) && !input.name.toLowerCase().endsWith(".zip"));
  if (unsupported.length) {
    await fail(() => translate(locale, "unsupportedBatchInputs", { names: unsupported.map(input => input.name).join(", ") }), {
      input: inputs.map(item => item.name).filter(Boolean).join(", ")
    });
    return;
  }
  if (inputs.length > 1 && inputs.some(isFolder)) {
    await fail(() => translate(locale, "batchZipOnly"), { input: inputs.map(item => item.name).filter(Boolean).join(", ") });
    return;
  }
  releaseFailureDownloadUrls();
  verifiedRelease = undefined;
  worker?.terminate();
  if (downloadUrl) { URL.revokeObjectURL(downloadUrl); downloadUrl = null; }
  selectedInputs = inputs;
  $("patch").value = "";
  patchRead = undefined;
  summaries = [];
  inspectionComplete = false;
  working = true;
  progressState = inputs.length > 1 ? { phaseKey: "inspectingFiles", fileKey: "inspectingBatch", fileValues: { count: inputs.length } } : { phaseKey: "inspectingFiles" };
  clearLog();
  for (const id of ["error", "done", "download", "warnings", "selection"]) $(id).hidden = true;
  $("result-announcement").textContent = "";
  $("acknowledge").checked = false;
  delete $("status").dataset.inspectionComplete;
  $("status").hidden = false;
  $("cancel").hidden = false;
  $("phase").textContent = translate(locale, "inspectingFiles");
  $("current-file").textContent = inputs.length > 1 ? translate(locale, "inspectingBatch", { count: inputs.length }) : inputs[0].name;
  $("percent").textContent = "";
  $("progress").removeAttribute("value");
  lock(true);
  update();
  try {
    const currentWorker = new Worker(new URL("./worker.mjs", import.meta.url), { type: "module" });
    worker = currentWorker;
    currentWorker.onmessage = event => onMessage(event, currentWorker);
    currentWorker.onerror = event => {
      if (currentWorker === worker) return fail(event?.message || (() => translate(locale, "workerStopped")));
    };
    currentWorker.onmessageerror = () => {
      if (currentWorker === worker) return fail(() => translate(locale, "workerStopped"));
    };
    currentWorker.postMessage({ type: "inspect", inputs, locale });
    loadReleaseInfo();
  } catch (error) {
    await fail(error.message);
  }
}

$("choose").onclick = () => { $("file").value = ""; $("file").click(); };
$("change").onclick = () => {
  if (working) return;
  const restoreFocus = document.activeElement === $("change");
  releaseFailureDownloadUrls();
  verifiedRelease = undefined;
  releaseVersion++;
  releaseRequest = null;
  worker?.terminate();
  worker = null;
  if (downloadUrl) { URL.revokeObjectURL(downloadUrl); downloadUrl = null; }
  selectedInputs = [];
  summaries = [];
  inspectionWarnings = [];
  inspectionComplete = false;
  completedResult = undefined;
  conversionSettings = undefined;
  $("result-folders").hidden = true;
  $("result-folders-list").replaceChildren();
  errorState = null;
  cleanupWarnings = [];
  renderCleanupWarnings();
  releaseFailure = undefined;
  clearProgress();
  clearLog();
  $("status").hidden = true;
  delete $("status").dataset.inspectionComplete;
  $("file").value = "";
  $("folder").value = "";
  $("patch").value = "";
  patchRead = undefined;
  $("app-list").replaceChildren();
  for (const id of ["selection", "warnings", "error", "done", "download", "app-list"]) $(id).hidden = true;
  $("result-announcement").textContent = "";
  $("acknowledge").checked = false;
  $("drop").hidden = false;
  update();
  if (restoreFocus) $("choose").focus();
};
$("choose-folder").onclick = () => { $("folder").value = ""; $("folder").click(); };
$("folder").onchange = () => {
  const files = [...$("folder").files].map(file => ({ path: file.webkitRelativePath, file }));
  $("folder").value = "";
  if (files.length) selectInputs([{ name: files[0].path.split("/")[0], files }]);
};
$("file").onchange = () => {
  const inputs = [...$("file").files].map(file => ({ name: file.name, file }));
  $("file").value = "";
  selectInputs(inputs);
};
for (const type of ["dragenter", "dragover"]) $("drop").addEventListener(type, event => { event.preventDefault(); if (!working) $("drop").classList.add("dragging"); });
$("drop").ondragleave = () => $("drop").classList.remove("dragging");
$("drop").ondrop = event => {
  event.preventDefault();
  $("drop").classList.remove("dragging");
  if (working) return;
  selectInputs([...event.dataTransfer.files].map(file => ({ name: file.name, file })));
};
for (const id of ["save", "acknowledge"]) $(id).addEventListener("change", update);
$("target").addEventListener("change", () => {
  if (inspectionComplete) {
    const target = document.querySelector('input[name="target"]:checked').value;
    if (target === "windows" && inspectionWarnings.some(isWindowsIconWarning)) $("acknowledge").checked = false;
    renderWarnings(target);
  }
  update();
});
$("cancel").onclick = () => {
  if (!$("cancel").hidden) {
    verifiedRelease = undefined;
    return fail(() => translate(locale, "cancelled"));
  }
};
async function outputFolderName(stem, target) {
  const encoder = new TextEncoder();
  const encodedStem = encoder.encode(stem);
  const targetSuffix = "-" + target;
  const maxBytes = 255;
  if (encodedStem.length + targetSuffix.length <= maxBytes) return stem + targetSuffix;

  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", encodedStem));
  const identifier = Array.from(digest.subarray(0, 6), byte => byte.toString(16).padStart(2, "0")).join("");
  const suffix = "-" + identifier + targetSuffix;
  const limit = maxBytes - suffix.length;
  let prefix = "";
  let used = 0;
  for (const character of stem) {
    used += encoder.encode(character).length;
    if (used > limit) break;
    prefix += character;
  }
  return prefix + suffix;
}
async function createZipSink(name, current) {
  let handle;
  let pickerPending = true;
  try {
    handle = await window.showSaveFilePicker({ suggestedName: name, types: [{ description: "ZIP archive", accept: { "application/zip": [".zip"] } }] });
    pickerPending = false;
    if (!current()) return null;
    const writable = await handle.createWritable();
    if (!current()) {
      await writable.abort().catch(() => {});
      return null;
    }
    return { writable, name: typeof handle.name === "string" && handle.name ? handle.name : null };
  } catch (error) {
    if (pickerPending && error.name === "AbortError") return null;
    if (error.name === "AbortError" && handle) {
      throw localizedError(() => translate(locale, "errorPrefixed", { name: handle.name, message: error.message || error.name }));
    }
    if (error.name === "NotAllowedError" || error.name === "SecurityError") throw localizedError(() => translate(locale, "zipDirectDenied"));
    throw error;
  }
}
$("remove-patch").onclick = () => {
  if ($("remove-patch").disabled || $("remove-patch").hidden) return;
  const restoreFocus = document.activeElement === $("remove-patch");
  $("patch").value = "";
  $("patch").onchange();
  if (restoreFocus) $("patch").focus();
};
$("patch").onchange = async () => {
  if (errorState?.patchError) {
    releaseFailureDownloadUrls();
    errorState = null;
    $("error").hidden = true;
  }
  const source = $("patch").files?.[0];
  if (!source || source.size > PATCH_LIMIT) {
    patchRead = undefined;
    update();
    return;
  }
  const read = { source, pending: true };
  patchRead = read;
  update();
  try {
    const bytes = await source.arrayBuffer();
    new TextDecoder("utf-8", { fatal: true }).decode(bytes);
    read.file = new File([bytes], source.name, { type: source.type, lastModified: source.lastModified });
  } catch {
    read.file = undefined;
  }
  read.pending = false;
  if (patchRead === read) update();
};
$("convert").onclick = async () => {
  if ($("convert").disabled) return;
  verifiedRelease = undefined;
  const selectedPatch = selectedInputs.length === 1 ? $("patch").files?.[0] : undefined;
  if (selectedPatch && selectedPatch.size > PATCH_LIMIT) {
    await fail(() => translate(locale, "patchTooLarge"), { keepInspection: true, patchError: true, input: selectedPatch.name });
    return;
  }
  const patchFile = patchRead?.source === selectedPatch ? patchRead?.file : undefined;
  if (selectedPatch && !patchFile) {
    await fail(() => translate(locale, "patchReadError"), { keepInspection: true, patchError: true, input: selectedPatch.name });
    return;
  }
  const currentWorker = worker;
  const count = selectedInputs.length;
  const restoreFocus = document.activeElement === $("convert");
  let preparingOutput = true;
  const status = $("status");
  status.hidden = true;
  delete status.dataset.inspectionComplete;
  working = true;
  progressState = count > 1
    ? { phaseKey: "phasePreparingConversion", fileKey: "batchArchiveName", fileValues: { count } }
    : { phaseKey: "phasePreparingConversion" };
  $("status").hidden = false;
  $("current-file").textContent = count === 1 ? selectedInputs[0].name : "";
  $("percent").textContent = "";
  $("progress").removeAttribute("value");
  $("error").hidden = true;
  lock(true);
  update();
  try {
    const target = document.querySelector('input[name="target"]:checked').value;
    if ($("save").value === "zip") {
      $("cancel").hidden = false;
      const name = zipFilename(selectedInputs, target);
      const output = await createZipSink(name, () => currentWorker === worker);
      if (output === null) {
        if (currentWorker !== worker) return;
        clearProgress();
        $("status").hidden = true;
        $("cancel").hidden = true;
        working = false;
        lock(false);
        update();
        if (restoreFocus && document.activeElement === document.body) $("convert").focus();
        return;
      }
      sink = output.writable;
      sinkName = output.name;
      sinkErrorName = output.name ?? name;
    } else if ($("save").value === "disk") {
      $("cancel").hidden = false;
      const stem = inputStem(selectedInputs[0]);
      let parent;
      try {
        parent = await window.showDirectoryPicker({ mode: "readwrite" });
      } catch (error) {
        if (currentWorker !== worker) return;
        if (error.name !== "AbortError") throw error;
        clearProgress();
        $("status").hidden = true;
        $("cancel").hidden = true;
        working = false;
        lock(false);
        update();
        if (restoreFocus && document.activeElement === document.body) $("convert").focus();
        return;
      }
      if (currentWorker !== worker) return;
      const name = await outputFolderName(stem, target);
      const discard = async transaction => {
        try { await transaction.discard(); }
        catch (error) {
          const message = error instanceof Error ? error.message : String(error);
          if (errorState?.worker === currentWorker && !$("error").hidden) {
            errorState.appended.push({ key: "discardFolderFailed", values: { name, message } });
            errorState.renderedLocale = null;
            renderError();
          } else {
            cleanupWarnings.push({ name, message });
            renderCleanupWarnings();
          }
        }
      };
      let transaction;
      try {
        transaction = await OutputDirectoryTransaction.create(parent, name, folderLocks, locale, () => currentWorker === worker, discard);
      } catch (error) {
        const message = error instanceof Error ? error.message : String(error);
        throw localizedError(() => translate(locale, "createOutputFolderFailed", { name, message }));
      }
      if (!transaction) return;
      if (currentWorker !== worker) {
        await discard(transaction);
        return;
      }
      outputTransaction = transaction;
      outputDirectory = transaction.directory;
    }
    preparingOutput = false;
    $("cancel").hidden = false;
    $("error").hidden = true;
    const settings = { mode: $("save").value, toIntel: $("intel").checked };
    currentWorker.postMessage({ type: "convert", target, ...settings, patchFile, locale });
    conversionSettings = settings;
  } catch (error) {
    if (currentWorker !== worker) return;
    if (preparingOutput) await fail(error, { keepInspection: true });
    else return fail(error);
    if (currentWorker === worker && restoreFocus && document.activeElement === document.body) $("convert").focus();
  }
};
$("advanced").onclick = () => {
  $("advanced").ariaExpanded = $("advanced").ariaExpanded === "true" ? "false" : "true";
};
$("theme").onclick = () => {
  const dark = document.documentElement.dataset.theme ? document.documentElement.dataset.theme === "dark" : matchMedia("(prefers-color-scheme: dark)").matches;
  document.documentElement.dataset.theme = dark ? "light" : "dark";
};
const localeSelect = $("locale");
for (const { code, name, direction } of locales) {
  const option = document.createElement("option");
  option.value = code;
  option.textContent = name;
  option.lang = code;
  option.dir = direction;
  localeSelect.append(option);
}
localeSelect.value = locale;
localeSelect.hidden = false;
localeSelect.onchange = () => {
  locale = localeSelect.value;
  $("result-announcement").textContent = "";
  setLocale(locale);
  updateLocaleLabels();
  if (inspectionComplete && selectedInputs.length > 1) renderSelection();
  if (!$("warnings").hidden) renderWarnings();
  renderCleanupWarnings();
  renderResult();
  update();
};
updateLocaleLabels();
update();
lock(false);
$("retry-release").onclick = () => {
  const target = document.querySelector('input[name="target"]:checked').value;
  if (!inspectionComplete || working || (!releaseFailure && (!release || releaseAsset(release, target))) || releaseRequest) return;
  const restoreFocus = document.activeElement === $("retry-release");
  loadReleaseInfo();
  update();
  if (restoreFocus) $("save").focus();
};

function loadReleaseInfo() {
  if (releaseRequest) return;
  releaseFailure = undefined;
  release = undefined;
  const version = ++releaseVersion;
  releaseRequest = fetch("./release.json", { cache: "no-cache" }).then(response => {
    if (!response.ok) throw localizedError(() => translate(locale, "cannotLoadReleaseInfo", { status: response.status, hint: response.status === 404 ? translate(locale, "cannotLoadReleaseInfoHint") : "" }));
    return response.json().catch(error => {
      if (error instanceof SyntaxError) throw localizedError(() => translate(locale, "invalidReleaseInfo"));
      throw error;
    });
  }).then(value => {
    if (version !== releaseVersion) return;
    if (!validReleaseInfo(value)) throw localizedError(() => translate(locale, "invalidReleaseInfo"));
    release = value;
    update();
  }).catch(error => {
    if (version !== releaseVersion) return;
    const message = error instanceof TypeError ? () => translate(locale, "cannotReachReleaseInfo") : error;
    if (!worker) return fail(message);
    releaseFailure = message;
    update();
  }).finally(() => { if (version === releaseVersion) releaseRequest = null; });
}

window.addEventListener?.("beforeunload", event => {
  if (working) event.preventDefault();
});

if (supported) loadReleaseInfo();
