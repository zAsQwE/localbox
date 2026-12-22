"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { layoutPaths, translationManifest, registryFiles } = require("./client-paths.js");
const { registry, literal } = require("./client-updates.js");
const cache = new Map();
const ROOT = path.resolve(__dirname, "../..");
const clientRoot = path.resolve(ROOT, "server", process.env.LOCALBOX_CLIENT_DIR || "../client");
const roots = {
  en: clientRoot,
  ru: clientRoot,
};

// Parse literal registries without evaluating scripts from downloaded clients.
function objectEnd(source, start) {
  let depth = 0,
    quote = "",
    comment = "";
  for (let i = start; i < source.length; i++) {
    const c = source[i],
      next = source[i + 1];
    if (comment === "line") {
      if (c === "\n") comment = "";
      continue;
    }
    if (comment === "block") {
      if (c === "*" && next === "/") {
        comment = "";
        i++;
      }
      continue;
    }
    if (quote) {
      if (c === "\\") i++;
      else if (c === quote) quote = "";
      continue;
    }
    if (c === "/" && next === "/") {
      comment = "line";
      i++;
      continue;
    }
    if (c === "/" && next === "*") {
      comment = "block";
      i++;
      continue;
    }
    if (c === '"' || c === "'" || c === "`") {
      quote = c;
      continue;
    }
    if (c === "{") depth++;
    if (c === "}" && !--depth) return i;
  }
  return -1;
}
function uncomment(source) {
  let result = "",
    quote = "";
  for (let i = 0; i < source.length; i++) {
    const c = source[i],
      next = source[i + 1];
    if (quote) {
      result += c;
      if (c === "\\") result += source[++i] || "";
      else if (c === quote) quote = "";
      continue;
    }
    if (c === '"' || c === "'" || c === "`") {
      quote = c;
      result += c;
      continue;
    }
    if (c === "/" && next === "/") {
      while (i < source.length && source[i] !== "\n") i++;
      result += "\n";
      continue;
    }
    if (c === "/" && next === "*") {
      i += 2;
      while (i < source.length && !(source[i] === "*" && source[i + 1] === "/"))
        i++;
      i++;
      result += " ";
      continue;
    }
    result += c;
  }
  return result;
}
function clean(relative) {
  return (
    typeof relative === "string" &&
    !/[\\\0:?#]/.test(relative) &&
    !relative.startsWith("/") &&
    relative.split("/").every((p) => p && !p.startsWith("."))
  );
}
function resolve(root, relative, language = "en") {
  if (!clean(relative)) return null;
  const files = language === "ru" ? translationManifest(root).files : {};
  const candidates = layoutPaths(relative);
  // A translated alias in either directory layout takes precedence over
  // English files at the original or flattened path.
  const paths = [
    ...candidates.filter(candidate => Object.hasOwn(files, candidate)).map(candidate => files[candidate]),
    ...candidates.filter(candidate => !Object.hasOwn(files, candidate)),
  ];
  for (const mapped of paths) {
    let current = root,
      valid = true;
    for (const segment of mapped.split("/")) {
      current = path.join(current, segment);
      try {
        if (fs.lstatSync(current).isSymbolicLink()) {
          valid = false;
          break;
        }
      } catch {
        valid = false;
        break;
      }
    }
    try {
      if (valid && fs.statSync(current).isFile()) return current;
    } catch {}
  }
  return null;
}
function branches(language) {
  const root = roots[language];
  const manifest = translationManifest(root);
  if (language === "ru" && manifest.catalog?.branches) {
    const key = root + ":ru";
    const stamp = manifest.fileStamp;
    if (cache.get(key)?.stamp === stamp) return cache.get(key).branches;
    const result = [];
    for (const branch of manifest.catalog.branches) {
      if (!branch || typeof branch.name !== "string" || !branch.bundles || typeof branch.bundles !== "object") continue;
      const bundles = new Map();
      for (const [tag, bundle] of Object.entries(branch.bundles)) {
        if (!bundle || !clean(bundle.base + "/" + bundle.file) || !Array.isArray(bundle.css) ||
            !bundle.css.every(file => clean(bundle.base + "/" + file))) continue;
        bundles.set(tag, {
          base: bundle.base, file: bundle.file, css: bundle.css,
          version: String(bundle.version || ""), name: String(bundle.name || ""),
          available: !!resolve(root, bundle.base + "/" + bundle.file, language) &&
            bundle.css.every(file => !!resolve(root, bundle.base + "/" + file, language)),
        });
      }
      result.push({ name: branch.name, language, bundles });
    }
    cache.set(key, { stamp, branches: result });
    return result;
  }
  let files;
  try {
    files = registryFiles(root, language);
  } catch {
    return [];
  }
  const stamp = (translationManifest(root).fileStamp || "") + "|" + files
    .map((name) => {
      const stat = fs.statSync(path.join(root, name));
      return name + ":" + stat.size + ":" + stat.mtimeMs;
    })
    .join("|");
  const key = root + ":" + language;
  if (cache.get(key)?.stamp === stamp) return cache.get(key).branches;
  const result = [];
  for (const file of files) {
    const source = fs.readFileSync(path.join(root, file), "utf8");
    const pattern =
      /(?:^|[,{])\s*(?:"([^"\n]+)"|'([^'\n]+)'|([\w$-]+))\s*:\s*\{\s*["']?sha["']?\s*:/g;
    for (const match of source.matchAll(pattern)) {
      const start = source.indexOf("{", match.index + match[0].indexOf(":"));
      const end = objectEnd(source, start);
      if (end < 0) continue;
      const body = source.slice(start, end + 1),
        bundleStart = /\bbundles["']?\s*:\s*\{/.exec(body);
      if (!bundleStart) continue;
      const offset = body.indexOf("{", bundleStart.index),
        last = objectEnd(body, offset);
      const bundles = new Map(),
        table = uncomment(body.slice(offset + 1, last));
      const p =
        /(?:^|[,{}])\s*(?:"([^"\n]+)"|'([^'\n]+)'|([\w$-]+))\s*:\s*\{([^{}]{1,1800})\}/g;
      for (const b of table.matchAll(p)) {
        const tag = b[1] || b[2] || b[3],
          text = b[4],
          base = literal(text, "base"),
          entry = literal(text, "file");
        if (!base || !entry || !clean(base + "/" + entry)) continue;
        const css = text.match(/\bcss["']?\s*:\s*\[([^\]]*)\]/)?.[1] || "";
        const styles = [...css.matchAll(/["']([^"']+)["']/g)].map((m) => m[1]);
        bundles.set(tag, {
          base,
          file: entry,
          css: styles,
          version: literal(text, "version") || "",
          name: literal(text, "customname") || "",
          available:
            !!resolve(root, base + "/" + entry, language) &&
            styles.every((css) => !!resolve(root, base + "/" + css, language)),
        });
      }
      result.push({
        name: match[1] || match[2] || match[3],
        bundles,
        language,
      });
    }
  }
  cache.set(key, { stamp, branches: result });
  return result;
}
function options(tag) {
  const result = [];
  for (const language of ["ru", "en"])
    for (const branch of branches(language)) {
      const bundle = branch.bundles.get(tag);
      if (!bundle) continue;
      const id = language + ":" + branch.name;
      result.push({
        id,
        label:
          language === "en"
            ? "Оригинал · English"
            : branch.name === "main"
              ? "Основной перевод · Русский"
              : branch.name,
        language,
        kind: branch.name === "mods" ? "mod" : "translation",
        ...bundle,
      });
    }
  return result;
}
function games() {
  const en = registry(roots.en).games,
    ru = registry(roots.ru, "ru").games;
  return [...en.values()]
    .filter((g) => !g.tag.startsWith("@"))
    .map((g) => ({
      ...g,
      name: ru.get(g.tag)?.name || g.name,
      english: g.name,
    }));
}
function variant(tag, id) {
  return options(tag).find((item) => item.id === id && item.available) || null;
}
module.exports = { roots, options, games, variant, resolve, branches };
