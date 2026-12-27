import { translate } from "./i18n.mjs";

export const FAILURE_LOG_TAIL = 150;

export function failureReport({ message, phase, input, target, mode, toIntel, release, releaseVerified = true, log, omittedLogLines = 0, locale = "en" }) {
  const context = [];
  if (phase) context.push(translate(locale, "reportPhase", { phase }));
  if (input) context.push(translate(locale, "reportInput", { input }));
  if (target) context.push(translate(locale, "reportTarget", { target }));
  if (typeof mode === "string") context.push(translate(locale, "reportMode", { mode }));
  if (typeof toIntel === "boolean") context.push(translate(locale, "reportIntel", { enabled: String(toIntel) }));
  if (release?.tag) {
    const revision = typeof release.revision === "string" && /^[0-9a-f]{40}$/u.test(release.revision) ? release.revision : null;
    const tag = revision ? `${release.tag} (${revision})` : release.tag;
    context.push(translate(locale, releaseVerified ? "reportLibraries" : "reportAdvertisedLibraries", { tag }));
  }
  const tail = (log ?? []).slice(-FAILURE_LOG_TAIL);
  const sections = [String(message)];
  if (context.length) sections.push(context.join("\n"));
  if (tail.length) sections.push(translate(locale, "reportLog", { count: tail.length, log: tail.join("\n") }));
  if (omittedLogLines > 0) sections.push(translate(locale, "reportOmittedLogLines", { count: omittedLogLines }));
  return sections.join("\n\n");
}
