import { translate } from "./i18n.mjs";

function collisionError(locale, key, name) {
  const localized = language => translate(language, key, { name });
  return Object.defineProperty(new Error(localized(locale)), "localized", { value: localized });
}

export class OutputDirectoryTransaction {
  #state = "open";
  #discard;
  #locale;

  constructor(parent, name, directory, locale = "en") {
    this.parent = parent;
    this.name = name;
    this.directory = directory;
    this.#locale = locale;
  }

  static create(parent, name, locks, locale = "en", isCurrent = () => true, discard = transaction => transaction.discard()) {
    return locks.request("anyps5-output-directory", async () => {
      if (!isCurrent()) return null;
      try {
        await parent.getDirectoryHandle(name);
      } catch (error) {
        if (error.name === "TypeMismatchError") throw collisionError(locale, "outputPathCollision", name);
        if (error.name !== "NotFoundError") throw error;
        if (!isCurrent()) return null;
        const directory = await parent.getDirectoryHandle(name, { create: true });
        const transaction = new OutputDirectoryTransaction(parent, name, directory, locale);
        if (isCurrent()) return transaction;
        await discard(transaction);
        return null;
      }
      throw collisionError(locale, "folderAlreadyExists", name);
    });
  }

  commit() {
    if (this.#state !== "open") throw new Error(translate(this.#locale, "transactionInactive"));
    this.#state = "committed";
  }

  discard() {
    if (this.#state === "discarding") return this.#discard;
    if (this.#state !== "open") return Promise.resolve();
    this.#state = "discarding";
    this.#discard = Promise.resolve().then(() => this.parent.removeEntry(this.name, { recursive: true })).then(
      () => { this.#state = "discarded"; },
      error => {
        if (error?.name === "NotFoundError") {
          this.#state = "discarded";
          return;
        }
        this.#state = "open";
        throw error;
      }
    );
    return this.#discard;
  }
}

export async function abortAndDiscardOutput(transaction, sink, locale = "en") {
  const failures = [];
  if (sink) {
    try { await sink.abort(); }
    catch (error) { failures.push(translate(locale, "discardFileFailed", { message: error instanceof Error ? error.message : String(error) })); }
  }
  if (transaction) {
    try { await transaction.discard(); }
    catch (error) { failures.push(translate(locale, "discardFolderFailed", { name: transaction.name, message: error instanceof Error ? error.message : String(error) })); }
  }
  return failures;
}
