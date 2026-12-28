import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { apply, current, locales, messages, pluralCount, set, translate } from "../i18n.mjs";

function placeholders(text) {
  return [...text.matchAll(/\{(\w+)\}/gu)].map(match => match[1]).sort();
}

class FakeElement {
  constructor(dataset = {}) {
    this.dataset = dataset;
    this.textContent = "";
    this.attributes = {};
  }
  setAttribute(name, value) { this.attributes[name] = value; }
}

function stubGlobal(name, value, t) {
  const original = Object.getOwnPropertyDescriptor(globalThis, name);
  Object.defineProperty(globalThis, name, { value, configurable: true, writable: true });
  t.after(() => {
    if (original) Object.defineProperty(globalThis, name, original);
    else delete globalThis[name];
  });
}

function stubDocument(elements) {
  return {
    documentElement: { lang: "", dir: "" },
    querySelectorAll(selector) {
      if (selector === "[data-i18n]") return elements.filter(el => el.dataset.i18n !== undefined);
      if (selector === "[data-i18n-attr]") return elements.filter(el => el.dataset.i18nAttr !== undefined);
      return [];
    }
  };
}

test("every shipped locale has exactly the English keys", () => {
  const englishKeys = Object.keys(messages.en).sort();
  assert.ok(englishKeys.length > 0);
  for (const { code } of locales) {
    if (code === "en") continue;
    assert.deepEqual(Object.keys(messages[code]).sort(), englishKeys, `${code} has missing or extra keys compared to English`);
  }
});

test("placeholders match the English source for every key and locale", () => {
  for (const { code } of locales) {
    if (code === "en") continue;
    for (const key of Object.keys(messages.en)) {
      assert.deepEqual(placeholders(messages[code][key]), placeholders(messages.en[key]), `${code}.${key} placeholders differ from English`);
    }
  }
});

test("file and module counts use each locale's plural forms", () => {
  for (const { code } of locales) {
    const rules = new Intl.PluralRules(code);
    const counts = new Set([0, 1, 2, 3, 5, 11, 21, 100]);
    for (const count of counts) {
      const category = rules.select(count);
      for (const noun of ["file", "module"]) {
        const key = `${noun}Count_${category}`;
        assert.ok(messages[code][key], `${code} is missing ${key}`);
        assert.equal(pluralCount(code, noun, count), messages[code][key].replace("{count}", String(count)));
      }
    }
  }
  assert.equal(pluralCount("en", "file", 1), "1 file");
  assert.equal(pluralCount("de", "file", 1), "1 Datei");
  assert.equal(pluralCount("xx", "file", 2), "2 files");
});

test("index.html has no visible text literal without data-i18n or data-i18n-attr", () => {
  const html = readFileSync(new URL("../index.html", import.meta.url), "utf8");
  const body = html.slice(html.indexOf("<body>"));
  const whitelist = new Set(["AnyPS5", "GitHub", "Discord", "sce_sys/", "sce_module/", "sce_modules/", "prx/", "Windows", "Linux", ".exe", ".elf", "ZIP", "↗", "◐"]);
  const withLetters = /[A-Za-zÀ-ÖØ-öø-ÿ]/u;
  const tokens = [...body.matchAll(/<[^>]+>|[^<]+/gu)].map(match => match[0]);
  let lastOpenTag = "";
  for (const token of tokens) {
    if (token.startsWith("<")) {
      if (!token.startsWith("</")) lastOpenTag = token;
      continue;
    }
    const trimmed = token.replace(/&amp;/gu, "&").replace(/&nbsp;/gu, " ").trim();
    if (!trimmed || !withLetters.test(trimmed) || whitelist.has(trimmed)) continue;
    assert.ok(/data-i18n(?:-attr)?=/u.test(lastOpenTag), `Untranslated text "${trimmed}" after ${lastOpenTag}`);
  }
});

test("translate returns German, falls back to English for unknown keys and unknown locales", () => {
  assert.equal(translate("de", "cancelButton"), messages.de.cancelButton);
  assert.notEqual(messages.de.cancelButton, messages.en.cancelButton);
  assert.equal(translate("de", "__does_not_exist__"), "__does_not_exist__");
  assert.equal(translate("xx", "cancelButton"), messages.en.cancelButton);
});

test("translate substitutes placeholders", () => {
  assert.equal(translate("en", "unsafeZipPath", { name: "evil.txt" }), "Unsafe ZIP path: evil.txt");
  assert.equal(translate("de", "unsafeZipPath", { name: "evil.txt" }), messages.de.unsafeZipPath.replace("{name}", "evil.txt"));
});

test("startup follows the first supported browser language unless a saved locale exists", t => {
  const storage = { value: null, getItem() { return this.value; }, setItem(_key, value) { this.value = value; } };
  const browser = { languages: ["pt-BR", "de-DE"], language: "en-US" };
  const fakeDocument = stubDocument([new FakeElement({ i18n: "heroTitle" })]);
  stubGlobal("navigator", browser, t);
  stubGlobal("localStorage", storage, t);
  stubGlobal("document", fakeDocument, t);

  assert.equal(current(), "pt-BR");
  browser.languages = ["de-DE"];
  assert.equal(current(), "de");
  browser.languages = ["unsupported-ZZ", "ar-EG"];
  apply(current());
  assert.equal(current(), "ar");
  assert.equal(fakeDocument.documentElement.dir, "rtl");

  storage.value = "es";
  assert.equal(current(), "es");
  storage.value = "unsupported";
  browser.languages = [];
  browser.language = "fr-CA";
  assert.equal(current(), "fr");
});

test("apply sets lang, dir, text content and attributes for a locale", t => {
  const textNode = new FakeElement({ i18n: "cancelButton" });
  const attrNode = new FakeElement({ i18nAttr: "aria-label:themeToggle" });
  const fakeDocument = stubDocument([textNode, attrNode]);
  stubGlobal("document", fakeDocument, t);

  apply("de");

  assert.equal(fakeDocument.documentElement.lang, "de");
  assert.equal(fakeDocument.documentElement.dir, "ltr");
  assert.equal(textNode.textContent, messages.de.cancelButton);
  assert.equal(attrNode.attributes["aria-label"], messages.de.themeToggle);
});

test("Arabic applies right-to-left direction and persists across reloads", t => {
  const store = new Map();
  const fakeDocument = stubDocument([new FakeElement({ i18n: "heroTitle" })]);
  stubGlobal("document", fakeDocument, t);
  stubGlobal("localStorage", { getItem: key => store.get(key) ?? null, setItem: (key, value) => { store.set(key, value); } }, t);

  set("ar");
  assert.equal(current(), "ar");
  assert.equal(fakeDocument.documentElement.lang, "ar");
  assert.equal(fakeDocument.documentElement.dir, "rtl");
  assert.equal(fakeDocument.querySelectorAll("[data-i18n]")[0].textContent, messages.ar.heroTitle);
  assert.match(messages.ar.heroTitle, /\p{Script=Arabic}/u);
  apply("en");
  assert.equal(fakeDocument.documentElement.dir, "ltr");
  apply(current());
  assert.equal(fakeDocument.documentElement.dir, "rtl");
});

test("Brazilian Portuguese applies pt-BR left-to-right and persists across reloads", t => {
  const store = new Map();
  const fakeDocument = stubDocument([new FakeElement({ i18n: "heroTitle" })]);
  stubGlobal("document", fakeDocument, t);
  stubGlobal("localStorage", { getItem: key => store.get(key) ?? null, setItem: (key, value) => { store.set(key, value); } }, t);

  set("pt-BR");
  assert.equal(store.get("anyps5.converter.locale"), "pt-BR");
  assert.equal(current(), "pt-BR");
  assert.equal(fakeDocument.documentElement.lang, "pt-BR");
  assert.equal(fakeDocument.documentElement.dir, "ltr");
  assert.equal(fakeDocument.querySelectorAll("[data-i18n]")[0].textContent, messages["pt-BR"].heroTitle);
  assert.notEqual(messages["pt-BR"].heroTitle, messages.en.heroTitle);
  assert.equal(translate("pt-BR", "unsafeZipPath", { name: "evil.txt" }), "Caminho inseguro no ZIP: evil.txt");
});

test("a saved locale choice is applied at start", t => {
  const store = new Map([["anyps5.converter.locale", "de"]]);
  stubGlobal("localStorage", { getItem: key => store.get(key) ?? null, setItem: (key, value) => { store.set(key, value); } }, t);
  const fakeDocument = stubDocument([]);
  stubGlobal("document", fakeDocument, t);

  assert.equal(current(), "de");
  apply(current());
  assert.equal(fakeDocument.documentElement.lang, "de");
});

test("without a saved choice the default locale is English", t => {
  stubGlobal("localStorage", { getItem: () => null, setItem: () => {} }, t);
  assert.equal(current(), "en");
});

test("set() persists the locale to localStorage and applies it", t => {
  const store = new Map();
  stubGlobal("localStorage", { getItem: key => store.get(key) ?? null, setItem: (key, value) => { store.set(key, value); } }, t);
  const fakeDocument = stubDocument([]);
  stubGlobal("document", fakeDocument, t);

  set("de");

  assert.equal(store.get("anyps5.converter.locale"), "de");
  assert.equal(current(), "de");
  assert.equal(fakeDocument.documentElement.lang, "de");
});

test("index.html associates guidance notes with the convert, save and patch controls", () => {
  const html = readFileSync(new URL("../index.html", import.meta.url), "utf8");
  const ids = new Set([...html.matchAll(/\bid="([^"]+)"/gu)].map(match => match[1]));
  for (const [control, expected] of [
    ["convert", ["ready-note", "release-message"]],
    ["save", ["save-note"]],
    ["patch", ["patch-note"]]
  ]) {
    const tag = html.match(new RegExp(`<[^>]+\\bid="${control}"[^>]*>`, "u"))?.[0];
    assert.ok(tag, `Missing #${control}`);
    const describedBy = tag.match(/\baria-describedby="([^"]+)"/u)?.[1]?.split(/\s+/u) ?? [];
    assert.deepEqual(describedBy, expected);
    for (const target of describedBy) assert.ok(ids.has(target), `Missing aria-describedby target #${target}`);
  }
});
