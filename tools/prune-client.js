#!/usr/bin/env node
"use strict";
const fs = require("node:fs"), path = require("node:path"), crypto = require("node:crypto");
const catalog = require("../server/lib/controller-catalog");
const { registry } = require("../server/lib/client-updates");
const { translationManifest } = require("../server/lib/client-paths");
const { references, TEXT } = require("./asset-references");

function filesUnder(root) {
    const result = [];
    function visit(directory) {
        for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
            if (entry.name.startsWith(".")) continue;
            const full = path.join(directory, entry.name);
            if (entry.isSymbolicLink()) throw Error("Client resource is a symbolic link: " + full);
            if (entry.isDirectory()) visit(full);
            else if (entry.isFile()) result.push(path.relative(root, full).split(path.sep).join("/"));
        }
    }
    visit(root);
    return result.sort();
}
const modPath = name => /^(?:mods|the_box|tdot|true_translation)\//.test(name);

function pruneClient(root, { dryRun = false } = {}) {
    root = path.resolve(root);
    const previous = { ...catalog.roots };
    Object.assign(catalog.roots, { en: root, ru: root });
    try {
        const manifest = translationManifest(root);
        // A plain English download or an unrecognized archive is left alone.
        if (!manifest.fileStamp) return { changed: false };
        const allBranches = catalog.branches("ru");
        if (!manifest.catalog && !allBranches.length) return { changed: false };
        const branches = allBranches.filter(branch => branch.name !== "main").map(branch => ({
            name: branch.name, language: "ru", bundles: Object.fromEntries([...branch.bundles]
                .filter(([, entry]) => entry.available && modPath(entry.base + "/"))
                .map(([tag, { base, file, css, version, name }]) => [tag, { base, file, css, version, name }])),
        })).filter(branch => Object.keys(branch.bundles).length);
        const games = [...registry(root, "ru").games.values()];
        const allFiles = filesUnder(root), owned = new Set(manifest.owned);
        const info = new Map();
        function fileInfo(relative) {
            if (!info.has(relative)) {
                const bytes = fs.readFileSync(path.join(root, relative));
                const hash = crypto.createHash("sha256").update(bytes).digest("hex");
                info.set(relative, { hash, size: bytes.length, key: bytes.length + ":" + hash + ":" + path.extname(relative).toLowerCase() });
            }
            return info.get(relative);
        }
        const beforeBytes = allFiles.reduce((sum, file) => sum + fs.statSync(path.join(root, file)).size, 0);
        // Prefer an existing English copy; keep original URLs through aliases.
        const canonical = new Map();
        for (const file of allFiles) if (!owned.has(file) && !modPath(file)) {
            const { key } = fileInfo(file);
            if (!canonical.has(key)) canonical.set(key, file);
        }
        const pending = [], seen = new Set(), needed = new Map();
        const add = relative => { if (!seen.has(relative)) { seen.add(relative); pending.push(relative); } };
        for (const file of allFiles) if (modPath(file)) add(file);
        // Retain aliases for dynamically assembled mod asset URLs on later runs.
        if (manifest.mode === "mods-only") Object.keys(manifest.files).forEach(add);
        for (const branch of branches) for (const bundle of Object.values(branch.bundles)) {
            add(bundle.base + "/" + bundle.file);
            bundle.css.forEach(file => add(bundle.base + "/" + file));
        }
        while (pending.length) {
            const relative = pending.pop();
            const absolute = catalog.resolve(root, relative, "ru") || catalog.resolve(root, relative);
            if (!absolute) continue; // An already missing optional dependency is not downloaded here.
            const physical = path.relative(root, absolute).split(path.sep).join("/");
            needed.set(relative, physical);
            if (!TEXT.has(path.extname(physical).toLowerCase())) continue;
            let source = fs.readFileSync(absolute, "utf8");
            for (const origin of ["https://bundles.jackbox.tv/", "https://jackbox.tv/", "https://www.jackbox.ru/", "https://jackbox.su/"])
                source = source.split(origin).join("https://jackbox.ru/");
            references(source, relative, "jackbox.ru").forEach(add);
        }
        const aliases = {}, keep = new Set(), copies = new Map(), hashes = new Map();
        for (const [relative, physical] of needed) {
            const entry = fileInfo(physical);
            let chosen = canonical.get(entry.key);
            if (!chosen) {
                chosen = modPath(physical) ? physical : "assets/shared/" + entry.hash + path.extname(physical).toLowerCase();
                canonical.set(entry.key, chosen);
                if (chosen !== physical) copies.set(chosen, physical);
            }
            aliases[relative] = chosen;
            keep.add(chosen);
            hashes.set(relative, entry.hash);
        }
        const remove = allFiles.filter(file => (owned.has(file) || modPath(file) || file.startsWith("slider/")) && !keep.has(file));
        const newOwned = [...keep].filter(file => owned.has(file) || copies.has(file)).sort();
        const next = { ...manifest, mode: "mods-only", files: aliases, owned: newOwned, scripts: [], catalog: { branches, games } };
        const result = { changed: true, mode: next.mode, variants: branches.reduce((sum, b) => sum + Object.keys(b.bundles).length, 0),
            removeFiles: remove.length, sharedAssets: copies.size, beforeBytes };
        if (dryRun) return result;
        for (const [destination, source] of copies) {
            const full = path.join(root, destination);
            fs.mkdirSync(path.dirname(full), { recursive: true });
            if (fs.existsSync(full)) {
                if (fileInfo(destination).hash !== fileInfo(source).hash) throw Error("Shared asset conflicts with an existing file: " + destination);
            } else fs.copyFileSync(path.join(root, source), full);
        }
        // Check replacements before changing the catalog or deleting source files.
        for (const [relative, destination] of Object.entries(aliases))
            if (fileInfo(destination).hash !== hashes.get(relative)) throw Error("Mod resource changed: " + relative);
        const temporary = path.join(root, ".localbox-ru.json.tmp");
        fs.writeFileSync(temporary, JSON.stringify(next, null, 2) + "\n");
        fs.renameSync(temporary, path.join(root, ".localbox-ru.json"));
        for (const file of remove) fs.unlinkSync(path.join(root, file));
        function emptyDirectories(directory) {
            for (const entry of fs.readdirSync(directory, { withFileTypes: true }))
                if (!entry.name.startsWith(".") && entry.isDirectory()) emptyDirectories(path.join(directory, entry.name));
            if (directory !== root && !fs.readdirSync(directory).length) fs.rmdirSync(directory);
        }
        emptyDirectories(root);
        result.afterBytes = filesUnder(root).reduce((sum, file) => sum + fs.statSync(path.join(root, file)).size, 0);
        result.savedBytes = result.beforeBytes - result.afterBytes;
        return result;
    } finally { Object.assign(catalog.roots, previous); }
}
if (require.main === module) {
    try {
        const args = process.argv.slice(2), index = args.indexOf("--client");
        const root = index >= 0 ? args[index + 1] : path.resolve(__dirname, "../client");
        if (!root) throw Error("Specify --client <directory>");
        console.log(JSON.stringify(pruneClient(root, { dryRun: args.includes("--dry-run") })));
    } catch (error) { console.error(error.message); process.exitCode = 1; }
}
module.exports = { pruneClient };
