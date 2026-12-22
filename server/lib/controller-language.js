"use strict";
const fs = require("node:fs");
const path = require("node:path");

const normalize = (value) => ["ru", "en"].includes(value) ? value : null;
function createLanguageSource({ file, language = "ru", interval = 300 } = {}) {
  let current = normalize(language) || "ru";
  let timer;
  const listeners = new Set();
  function read() {
    if (file) {
      try {
        if (fs.statSync(file).size <= 128 * 1024) {
          const settings = JSON.parse(
            fs.readFileSync(file, "utf8").replace(/^\uFEFF/, ""),
          );
          current = normalize(settings?.language) || current;
        }
      } catch { /* An incomplete save never resets the last valid language. */ }
    }
    return current;
  }
  function subscribe(listener) {
    listeners.add(listener);
    if (!timer) {
      let previous = read();
      timer = setInterval(() => {
        const next = read();
        if (next !== previous) {
          previous = next;
          for (const notify of listeners) notify(next);
        }
      }, interval);
      timer.unref();
    }
    return () => {
      listeners.delete(listener);
      if (!listeners.size) {
        clearInterval(timer);
        timer = null;
      }
    };
  }
  return { read, subscribe };
}
const language = createLanguageSource({
  file: process.env.LOCALBOX_LANGUAGE_FILE ||
    (!process.env.LOCALBOX_LANGUAGE
      ? path.resolve(__dirname, "../../launcher/localbox-settings.json")
      : null),
  language: process.env.LOCALBOX_LANGUAGE || "ru",
});
module.exports = language;
module.exports.createLanguageSource = createLanguageSource;
