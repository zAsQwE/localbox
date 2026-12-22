"use strict";
const fs = require("node:fs");
const path = require("node:path");
const translations = new Map();
const safe = (name) => typeof name === "string" && !!name &&
    !/[\\\0:?#]/.test(name) && !name.startsWith("/") &&
    name.split("/").every(part => !!part && !part.startsWith("."));

function translationManifest(directory) {
    const empty = { files: {}, owned: [], scripts: [] };
    const file = path.join(directory, ".localbox-ru.json");
    try {
        const stat = fs.lstatSync(file);
        if (!stat.isFile() || stat.size > 16 * 1024 * 1024) return empty;
        const stamp = stat.mtimeMs + ":" + stat.size;
        if (translations.get(file)?.stamp === stamp) return translations.get(file).data;
        const data = JSON.parse(fs.readFileSync(file, "utf8"));
        if (data.version !== 1 || !data.files || typeof data.files !== "object" || Array.isArray(data.files) ||
            !Object.entries(data.files).every(([a, b]) => safe(a) && safe(b)) ||
            ![data.owned, data.scripts].every(list => Array.isArray(list) && list.every(safe))) return empty;
        if (data.catalog && (!Array.isArray(data.catalog.branches) || !Array.isArray(data.catalog.games))) return empty;
        Object.defineProperty(data, "fileStamp", { value: stamp });
        translations.set(file, { stamp, data });
        return data;
    } catch { return empty; }
}

function registryFiles(directory, language = "en") {
    const manifest = translationManifest(directory);
    if (language === "ru") return manifest.scripts
        .filter(name => !name.includes("/") && /\.m?js$/.test(name))
        .map(name => manifest.files[name]).filter(Boolean);
    const owned = new Set(manifest.owned);
    return fs.readdirSync(directory).filter(name => /\.m?js$/.test(name) && !owned.has(name));
}

// A game base changed from main/pp7/quiplash3 to main/pp7-quiplash3.
// Keep the actual filename: different hashes must never be substituted.
function layoutPaths(relative) {
    const nested = relative.match(/^main\/(pp\d+|ppad)\/([^/]+)(\/.*)$/);
    if (nested) return [relative, `main/${nested[1]}-${nested[2]}${nested[3]}`];
    const flat = relative.match(/^main\/(pp\d+|ppad)-([^/]+)(\/.*)$/);
    if (flat) return [relative, `main/${flat[1]}/${flat[2]}${flat[3]}`];
    return [relative];
}

module.exports = { layoutPaths, translationManifest, registryFiles };
