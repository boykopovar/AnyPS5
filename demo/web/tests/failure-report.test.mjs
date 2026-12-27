import assert from "node:assert/strict";
import { test } from "node:test";
import { failureReport } from "../failure-report.mjs";

test("names the input, the phase and the libraries with the failure", () => {
  const report = failureReport({
    message: "FAIL: Executable output would overwrite the input executable",
    phase: "Converting PRX modules",
    input: "PPSA00000.zip \u00b7 app0/sce_module/libScePad.prx",
    target: "windows",
    release: { tag: "v1.4.4" },
    log: ["Inspecting archive", "FAIL: Executable output would overwrite the input executable"]
  });
  assert.match(report, /^FAIL: Executable output would overwrite the input executable/u);
  assert.match(report, /Phase: Converting PRX modules/u);
  assert.match(report, /Target: windows/u);
  assert.match(report, /Libraries: v1\.4\.4/u);
  assert.match(report, /Conversion log \(last 2 lines\):\nInspecting archive\nFAIL:/u);
});

test("keeps only the last 150 log lines", () => {
  const log = Array.from({ length: 200 }, (_, index) => `line ${index + 1}`);
  const report = failureReport({ message: "cancelled", log });
  const lines = report.split("\n").filter(line => line.startsWith("line "));
  assert.equal(lines.length, 150);
  assert.equal(lines[0], "line 51");
  assert.equal(lines.at(-1), "line 200");
});

test("reports omitted log lines separately from the retained tail", () => {
  const log = Array.from({ length: 152 }, (_, index) => `line ${index + 1}`);
  const report = failureReport({ message: "failed", log, omittedLogLines: 2 });
  assert.match(report, /Conversion log \(last 150 lines\):\nline 3/u);
  assert.match(report, /line 152\n\n2 earlier log lines were omitted\./u);
  assert.doesNotMatch(report, /(?:^|\n)line 2(?:\n|$)/u);
});

test("prints a bare message when there is no context or log", () => {
  assert.equal(failureReport({ message: "cancelled" }), "cancelled");
  assert.equal(failureReport({ message: "cancelled", log: [] }), "cancelled");
});

test("reports output mode and Intel conversion only when the settings are known", () => {
  const report = failureReport({ message: "failed", mode: "memory", toIntel: true });
  assert.match(report, /Output mode: memory\nIntel CPU conversion: true/u);
  assert.match(failureReport({ message: "failed", mode: "disk", toIntel: false, locale: "de" }), /Ausgabemodus: disk\nIntel-CPU-Konvertierung: false/u);
  assert.equal(failureReport({ message: "failed", mode: undefined, toIntel: undefined }), "failed");
});

test("includes a valid 40-character release revision and ignores malformed revisions", () => {
  const sha = "0123456789abcdef0123456789abcdef01234567";
  const withRevision = failureReport({
    message: "failed",
    release: { tag: "v0.1.6", revision: sha }
  });
  assert.match(withRevision, new RegExp(`Libraries: v0\\.1\\.6 \\(${sha}\\)`, "u"));

  for (const revision of ["not-a-sha", "0123456789ABCDEF0123456789ABCDEF01234567", sha.slice(0, 39), 12345]) {
    const ignored = failureReport({ message: "failed", release: { tag: "v0.1.6", revision } });
    assert.match(ignored, /^failed\n\nLibraries: v0\.1\.6$/u);
  }
});

test("distinguishes preview metadata from a verified downloaded release", () => {
  assert.match(failureReport({ message: "failed", release: { tag: "v1-preview" }, releaseVerified: false }), /Advertised libraries: v1-preview/u);
  assert.match(failureReport({ message: "failed", release: { tag: "v1.2.3" }, releaseVerified: true }), /Libraries: v1\.2\.3/u);
});
