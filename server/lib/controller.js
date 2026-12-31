"use strict";
const fs = require("node:fs");
const path = require("node:path");
const catalog = require("./controller-catalog.js");
const availability = require("./game-availability.js");
const language = require("./controller-language.js");
const ROOT = catalog.roots.en;
const active = () =>
  process.env.LOCALBOX_NO_CLIENT !== "1";
const reconnectMessage = () => language.read() === "en"
  ? "The host is reconnecting. Try again in a few seconds."
  : "Хост переподключается. Попробуйте снова через несколько секунд.";
const finishedMessage = () => language.read() === "en" ? "The game has ended." : "Игра завершилась.";
function artwork(tag) {
  const entry = catalog
    .options(tag)
    .find((item) => item.language === "en" && item.available);
  if (!entry) return null;
  for (const css of entry.css) {
    const file = catalog.resolve(catalog.roots.en, entry.base + "/" + css);
    if (!file) continue;
    const source = fs.readFileSync(file, "utf8");
    const pattern =
      /\.logo-image\s*\{[^}]*?background-image:\s*url\(["']?(\/[^)"']+)\.(png|webp|jpg)["']?\)/g;
    for (const match of source.matchAll(pattern)) {
      const relative = match[1].slice(1) + "." + match[2];
      if (catalog.resolve(catalog.roots.en, relative))
        return "/localbox/assets/en/" + relative;
    }
  }
  return null;
}
function branding(kind) {
  const entry = catalog
    .options("@connect")
    .find((item) => item.language === "en" && item.available);
  if (!entry) return null;
  for (const css of entry.css) {
    const file = catalog.resolve(catalog.roots.en, entry.base + "/" + css);
    if (!file) continue;
    const source = fs.readFileSync(file, "utf8");
    if (kind === "tv") {
      const match = source.match(
        /\.logo(?:\[[^\]]+\])?\s*\{[^}]*?background-image:\s*url\((["'])(data:image\/svg\+xml,[\s\S]*?)\1\)/,
      );
      if (match) {
        try {
          return decodeURIComponent(match[2].slice(match[2].indexOf(",") + 1));
        } catch {
          return null;
        }
      }
    } else if (kind === "games") {
      const match = source.match(
        /\.bottom-logo[^{]*\{[^}]*?background-image:\s*url\(["']?(\/[^)"']+)["']?\)/,
      );
      const logo =
        match && catalog.resolve(catalog.roots.en, match[1].slice(1));
      if (logo) return fs.readFileSync(logo, "utf8");
    }
  }
  return null;
}
function mount(app, rooms, { defaultRoomCode = "" } = {}) {
  app.get("/localbox/controller/language.js", (_req, res) => {
    res.type("js").set("Cache-Control", "no-store").send(
      "window.__LOCALBOX_CONTROLLER_CONFIG__=" +
        JSON.stringify({ language: language.read(), defaultRoomCode }) + ";",
    );
  });
  app.get("/localbox/controller/events", (_req, res) => {
    if (!active()) return res.sendStatus(404);
    res.set({
      "Content-Type": "text/event-stream",
      "Cache-Control": "no-store",
      Connection: "keep-alive",
      "X-Accel-Buffering": "no",
    });
    res.flushHeaders();
    const send = (value) =>
      res.write("data: " + JSON.stringify({ language: value }) + "\n\n");
    const unsubscribe = language.subscribe(send);
    const heartbeat = setInterval(() => res.write(": keep-alive\n\n"), 20000);
    res.on("close", () => {
      unsubscribe();
      clearInterval(heartbeat);
    });
    send(language.read());
  });
  app.get("/localbox/controller/rooms/:code/events", (req, res) => {
    const code = req.params.code;
    if (!code || code.length > 24) return res.sendStatus(400);
    res.set({
      "Content-Type": "text/event-stream",
      "Cache-Control": "no-store",
      Connection: "keep-alive",
      "X-Accel-Buffering": "no",
    });
    res.flushHeaders();
    const update = (changed) => {
      const room = rooms.get(code);
      const reconnecting = rooms.hostReconnecting(room);
      res.write(
        "data: " +
          JSON.stringify({
            exists: !!room && !room.closed,
            // Existing controllers leave the iframe on false. Preserve the active view during a pause.
            hostConnected: rooms.hostConnected(room) || reconnecting,
            hostReconnecting: reconnecting,
            ...(room?.gameFinished ? { gameFinished: true } : {}),
            ...(changed?.closed ? { reason: changed.closeReason } : {}),
          }) +
          "\n\n",
      );
    };
    const unsubscribe = rooms.onPresence(code, update);
    const heartbeat = setInterval(() => res.write(": keep-alive\n\n"), 20000);
    res.on("close", () => {
      clearInterval(heartbeat);
      unsubscribe();
    });
    update();
  });
  app.get("/localbox/controller/branding/:kind.svg", (req, res) => {
    if (process.env.LOCALBOX_NO_CLIENT === "1") return res.sendStatus(404);
    const svg = branding(req.params.kind);
    if (!svg) return res.sendStatus(404);
    res
      .type("image/svg+xml")
      .set({ "Cache-Control": "no-store", "X-Content-Type-Options": "nosniff" })
      .send(svg);
  });
  app.get("/localbox/assets/:language/*", (req, res, next) => {
    if (process.env.LOCALBOX_NO_CLIENT === "1") return next();
    if (!Object.hasOwn(catalog.roots, req.params.language))
      return res.sendStatus(404);
    const root = catalog.roots[req.params.language];
    if (!root) return res.sendStatus(404);
    const relative = req.params[0],
      file =
        catalog.resolve(root, relative, req.params.language) ||
        (req.params.language === "ru"
          ? catalog.resolve(catalog.roots.en, relative)
          : null);
    if (!file) {
      console.warn("[controller] Missing asset: " + relative);
      return res.sendStatus(404);
    }
    req.url = "/" + relative;
    req.localboxAssetPrefix = "/localbox/assets/" + req.params.language + "/";
    require("../client.js").serveAsset(file, req, res);
  });
  app.get("/localbox/controller/config", (_req, res) => {
    const games = catalog
      .games()
      .filter((game) => !availability.isDisabled(game.tag));
    res.set("Cache-Control", "no-store").send({
      language: language.read(),
      games: games.map((g) => ({
        tag: g.tag,
        name: g.name,
        english: g.english,
      })),
      featured: ["triviadeath2", "quiplash3", "triviadeath"]
        .map((tag) => ({
          ...games.find((g) => g.tag === tag),
          image: artwork(tag),
        }))
        .filter((g) => g.tag),
    });
  });
  app.get("/localbox/controller/rooms/:code", (req, res) => {
    res.set("Cache-Control", "no-store");
    const room = rooms.get(req.params.code);
    if (!room || room.closed)
      return res.status(404).send({
        error: "Такой комнаты пока нет. Проверьте код на экране игры.",
      });
    if (room.gameFinished)
      return res.status(410).send({ error: finishedMessage(), reason: "game-ended" });
    if (rooms.hostReconnecting(room))
      return res.status(503).send({ error: reconnectMessage() });
    if (!rooms.hostConnected(room))
      return res.status(410).send({ error: "Хост вышел из комнаты." });
    if (availability.isDisabled(room.appTag))
      return res.status(422).send({ error: availability.message });
    const game = catalog.games().find((g) => g.tag === room.appTag);
    const variants = catalog.options(room.appTag);
    res.set("Cache-Control", "no-store").send({
      code: room.code,
      sessionId: room.webSessionId,
      appTag: room.appTag,
      appId: room.appId,
      name: game?.name || room.appTag,
      english: game?.english || room.appTag,
      image: artwork(room.appTag),
      full: room.isFull(),
      locked: room.locked,
      audienceEnabled: room.audienceEnabled,
      password: !!room.password,
      maxPlayers: room.maxPlayers,
      playerCount: room.playerCount(),
      variants,
    });
  });
  app.get("/localbox/controller/bundle", (req, res) => {
    const room = rooms.get(String(req.query.code || ""));
    if (room?.gameFinished)
      return res.status(410).set("Cache-Control", "no-store")
        .send({ error: finishedMessage(), reason: "game-ended" });
    if (rooms.hostReconnecting(room))
      return res.status(503).set("Cache-Control", "no-store")
        .send({ error: reconnectMessage() });
    if (!rooms.hostConnected(room))
      return res
        .status(410)
        .set("Cache-Control", "no-store")
        .send({ error: "Хост вышел из комнаты." });
    const entry =
      room && catalog.variant(room.appTag, String(req.query.variant || ""));
    if (!entry)
      return res
        .status(404)
        .send({ error: "Этот перевод или мод не установлен." });
    const game = catalog.games().find((g) => g.tag === room.appTag);
    const prefix = "/localbox/assets/" + entry.language + "/";
    console.log("[controller] " + room.code + " " + room.appTag + " " + entry.id);
    res.set("Cache-Control", "no-store").send({
      script: prefix + entry.base + "/" + entry.file,
      css: entry.css.map((css) => prefix + entry.base + "/" + css),
      version: entry.version,
      language: entry.language,
      game: {
        appTag: room.appTag,
        appId: room.appId,
        code: room.code,
        locale: entry.language,
        features: game?.features || [],
        name: entry.name || game?.name || room.appTag,
      },
    });
  });
  app.get(
    ["/", "/index.html", "/localbox/controller", "/localbox/controller/"],
    (req, res, next) => {
      if (!active()) return next();
      res
        .set({
          "Cache-Control": "no-store",
          "X-Content-Type-Options": "nosniff",
        })
        .sendFile(path.join(ROOT, "index.html"));
    },
  );
  app.get("/localbox/controller/play", (req, res, next) =>
    process.env.LOCALBOX_NO_CLIENT === "1"
      ? next()
      : res
          .set("Cache-Control", "no-store")
          .sendFile(path.join(ROOT, "play.html")),
  );
  for (const name of ["app.js", "style.css", "play.js"])
    app.get("/localbox/controller/" + name, (_req, res) =>
      res
        .set({
          "Cache-Control": "no-store",
          "X-Content-Type-Options": "nosniff",
        })
        .sendFile(name === "play.js" ? path.join(__dirname, "controller-play.js") : path.join(ROOT, name)),
    );
  app.use("/localbox/controller", (_req, res) => res.sendStatus(404));
}
module.exports = { mount, artwork, branding };
