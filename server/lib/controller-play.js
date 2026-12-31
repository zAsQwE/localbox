(() => {
  "use strict";
  const notify = (type, extra = {}) =>
    parent.postMessage({ type, attempt, ...extra }, location.origin);
  let started = false,
    unmount,
    attempt,
    failed = false;
  const activeSockets = new Set();
  let language = window.__LOCALBOX_CONTROLLER_CONFIG__?.language === "en" ? "en" : "ru";
  const text = (ru, en) => language === "ru" ? ru : en;
  function setLanguage(value) {
    if (!["ru", "en"].includes(value)) return;
    language = value;
    document.documentElement.lang = value;
    const loading = document.getElementById("loading");
    if (loading) loading.textContent = text("Подключаем контроллер…", "Loading controller…");
  }
  setLanguage(language);
  const NativeWebSocket = window.WebSocket;
  // Observe the game connection; never create a second player connection.
  window.WebSocket = class extends NativeWebSocket {
    constructor(...args) {
      super(...args);
      if (
        /\/api\/v2\/(?:rooms|audience)\/.+\/play(?:\?|$)/.test(String(args[0]))
      ) {
        activeSockets.add(this);
        this.addEventListener("close", () => activeSockets.delete(this));
        this.addEventListener("message", (event) => {
          let message;
          try {
            message = JSON.parse(event.data);
          } catch {
            return;
          }
          if (message.opcode === "room/exit") notify("localbox:closed", {
            reason: message.result?.localboxReason || (message.result?.cause === 4 ? "kicked" : "host-left"),
          });
        });
      }
    }
  };
  window.tv = {
    register(controller) {
      window.localboxController = controller;
    },
  };
  function fail(error) {
    if (failed) return;
    failed = true;
    const message = (messages[error?.code] && text(...messages[error.code])) ||
      error?.message || String(error || text("Не удалось подключиться к игре.", "Could not connect to the game."));
    const loading = document.getElementById("loading");
    if (loading) loading.textContent = message;
    for (const socket of activeSockets) socket.close();
    notify("localbox:error", { message });
    console.error("[LocalBox controller]", message);
  }
  function deadline(promise, message) {
    let timer;
    return Promise.race([promise, new Promise((_, reject) => {
      timer = setTimeout(() => reject(Error(message)), 15000);
    })]).finally(() => clearTimeout(timer));
  }
  function load(url, type) {
    return new Promise((resolve, reject) => {
      const node = document.createElement(type === "css" ? "link" : "script");
      if (type === "css") {
        node.rel = "stylesheet";
        node.href = url;
      } else {
        node.type = "module";
        node.src = url;
      }
      node.onload = resolve;
      node.onerror = () =>
        reject(
          Error(
            text("Не удалось загрузить контроллер. Проверьте, установлен ли выбранный перевод или мод.", "Could not load the controller. Check that the selected translation or mod is installed."),
          ),
        );
      document.head.append(node);
    });
  }
  const messages = {
    1002: ["Игра отклонила подключение.", "The game rejected the connection."],
    2009: ["Комната уже закрыта для новых игроков.", "This room is closed to new players."],
    2010: ["Все места заняты.", "The room is full."],
    2013: ["Комната уже закрыта.", "This room has closed."],
    2019: ["Введите имя игрока.", "Enter a player name."],
    2023: ["Не удалось войти. Проверьте пароль и выбранный режим входа.", "Could not join. Check the room password and joining mode."],
  };
  window.addEventListener("message", async (event) => {
    if (
      event.origin !== location.origin ||
      event.source !== parent
    )
      return;
    if (event.data?.type === "localbox:language") {
      setLanguage(event.data.language);
      return;
    }
    if (event.data?.type !== "localbox:connect" || started) return;
    setLanguage(event.data.options.language);
    started = true;
    attempt = event.data.options.attempt;
    try {
      const { bundle, connect } = event.data.options;
      // URLs are supplied by the same-origin catalog, not by arbitrary page input.
      if (
        !bundle.script.startsWith("/localbox/assets/") ||
        bundle.css.some((url) => !url.startsWith("/localbox/assets/"))
      )
        throw Error(text("Неверный адрес контроллера.", "Invalid controller address."));
      // Third-party font imports may never finish on an offline network.
      // Mount the game independently of stylesheet loading.
      for (const url of bundle.css) load(url, "css").catch(error => console.warn(error.message));
      window.tv.manifest = { loader: { version: bundle.version || "LocalBox" } };
      await deadline(load(bundle.script, "js"), text("Истекло время загрузки контроллера.", "Controller loading timed out."));
      if (failed) return;
      if (!window.localboxController)
        throw Error(text("Этот контроллер не поддерживает подключение LocalBox.", "This controller does not support LocalBox connections."));
      const welcome = await deadline(window.localboxController.connect({
        ...connect,
        host: location.host,
        scheme: location.protocol === "https:" ? "wss" : "ws",
      }), text("Сервер не ответил на подключение игрока.", "The server did not respond to the player connection."));
      if (failed) return;
      unmount = window.localboxController.mount({
        welcome,
        room: bundle.game,
        app: bundle.game.appTag,
        type: "production",
        version: bundle.version,
        branch: bundle.language,
      });
      if (failed) return;
      const loading = document.getElementById("loading");
      const app = document.getElementById("app");
      // Vue controllers may wait for the first per-player entity from the host.
      // Keep a visible status until they actually render a screen.
      function showGame() {
        if (!app || !app.firstElementChild || (!app.textContent.trim() && !app.querySelector("canvas,button,input,img,svg"))) return false;
        loading?.remove();
        return true;
      }
      if (!showGame() && app) {
        if (loading) loading.textContent = text("Ожидаем данные от игры…", "Waiting for game data…");
        const observer = new MutationObserver(() => { if (showGame() || failed) observer.disconnect(); });
        observer.observe(app, { childList: true, subtree: true, characterData: true });
      }
      const originalOnError = window.tv.onError;
      window.tv.onError = (event, hint) => {
        if (event?.level === "error") {
          fail(hint?.originalException || event.message || text("Ошибка игрового контроллера.", "Game controller error."));
          return;
        }
        return originalOnError?.(event, hint);
      };
      notify("localbox:joined", {
        session: {
          id: welcome.id,
          secret: welcome.secret,
          name: welcome.name || connect.name,
        },
      });
    } catch (error) {
      fail(error);
    }
  });
  window.addEventListener("error", (event) => { if (started && event.error) fail(event.error); });
  window.addEventListener("unhandledrejection", (event) => { if (started && !unmount) fail(event.reason); });
  window.addEventListener("beforeunload", () => {
    try {
      unmount?.();
    } catch {}
  });
  notify("localbox:ready");
})();
