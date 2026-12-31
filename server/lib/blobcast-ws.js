"use strict";
//
// LocalBox — Blobcast (старый протокол, socket.io 0.9) поверх той же Room/entity-store.
// Транспорт socket.io: '1::' connect, '2:::' heartbeat, '5:::{json}' событие, '0::' disconnect.
// Собственная реализация LocalBox.
//

const mgr = require("./room.js");
const state = require("./state.js");
const network = require("./network.js");

const DEBUG = process.env.LOCALBOX_DEBUG === "1";
let nextId = 5000000;

module.exports = function handleBlobcast(client) {
    client.id = nextId++;
    client.server = "blobcast";
    client.roomCode = null;
    client.userId = null;
    client.isHost = false;
    client.isPlayer = false;

    client.sendBlob = (obj) => {
        if (!obj || Object.keys(obj).length === 0) return;
        if (DEBUG) console.log("[bc> " + client.id + "] " + JSON.stringify(obj).slice(0, 240));
        // Формат кадра проверен на работающем сервере (VPS): «5:::» + {name:"msg", args:[пакет]}.
        try { client.send("5:::" + network.stringify({ name: "msg", args: [obj] }, client, state.serverUrl)); } catch { /* закрыт */ }
    };

    client.send("1::"); // socket.io: соединение установлено
    const ping = setInterval(() => { try { client.send("2:::"); } catch {} }, 10000);

    function cleanup(explicit = false) {
        clearInterval(ping);
        const room = client.room;
        if (room) room.disconnect(client, explicit);
    }

    client.on("message", (data) => {
        const s = data.toString();
        if (DEBUG && s[0] === "5") console.log("[bc< " + client.id + "] " + s.slice(0, 240));
        const parts = s.split(":");
        if (parts.length < 3) return client.send("-1::");
        if (parts[0] === "0") { cleanup(); try { client.close(1000); } catch {} return; }
        if (parts[0] === "2") return; // heartbeat от клиента
        if (parts[0] !== "5") return; // прочие кадры (connect/ack и т.п.) молча игнорируем — не рвём сессию
        const json = s.slice(4);
        let msg;
        try { msg = JSON.parse(json); } catch { return client.send("-1::"); }
        if (!msg || typeof msg !== "object" || Array.isArray(msg)) return client.send("-1::");
        if (client.room && !client.room.isCurrent(client)) return client.send("-1::");
        const args = Array.isArray(msg.args) ? msg.args : [msg.args];
        args.forEach((arg) => {
            const action = arg && arg.action;
            try {
                if (Object.hasOwn(actions, action) && !actions[action](client, arg)) client.send("-1::");
            } catch { client.send("-1::"); }
            // неизвестные действия молча игнорируем (не рвём соединение)
        });
    });
    client.on("close", (code, reason) => {
        console.log("[bc] соединение " + client.id + " закрыто (code " + code +
            (reason && reason.length ? ", reason: " + reason.toString().slice(0, 120) : "") + ")");
        cleanup(code === 4000 || reason?.toString() === "localbox-leave");
    });
    client.on("error", () => {});
};

const actions = {
    CreateRoom(c, msg) {
        if (c.isHost || c.isPlayer) return false;
        if (typeof msg.userId !== "string" || !msg.userId || typeof msg.appId !== "string" || !msg.appId) return false;
        const tag = state.register({ appId: msg.appId, appTag: state.games.appIds[msg.appId] });
        const opts = msg.options || {};
        const forceRoomId = opts.forceRoomId || (process.env.LOCALBOX_ROOM_CODE || "").trim() || null;
        const peer = c._socket?.remoteAddress;
        // Хост уже создавал комнату, и его сокет дропнул (игры на socket.io 0.9 переподключаются,
        // снова пройдя /room → /socket.io/1 → CreateRoom). Возвращаем его в ТУ ЖЕ комнату,
        // чтобы код на экране не менялся и ожидавшие игроки не потерялись.
        const existing = mgr.list().find((r) => !r.closed && r.blobcast && r.appTag === tag &&
            r.hostUserId === msg.userId && r.blobcastPeer === peer && (!forceRoomId || r.code === forceRoomId));
        if (existing) {
            if (!mgr.hostReconnecting(existing)) return false;
            if (!existing.connect(c, msg.userId, "", "host", "blobcast")) return false;
            console.log("[blobcast] хост вернулся в комнату " + existing.code + " for " + tag + " userId: " + msg.userId);
            return true;
        }
        if (forceRoomId && mgr.get(forceRoomId)) return false;
        const room = new mgr.Room({
            appTag: tag, appId: msg.appId, userId: msg.userId,
            forceRoomId,
            maxPlayers: opts.maxPlayers, minPlayers: opts.minPlayers,
            audienceEnabled: opts.audienceEnabled, password: opts.password,
        }, state.serverUrl, state.games);
        room.blobcastPeer = peer;
        room.setEntity("object", "bc:room", ["r *"], { val: {} });
        mgr.add(room);
        if (!room.connect(c, msg.userId, "", "host", "blobcast")) return false;
        console.log("[blobcast] room", room.code, "for", tag, "host userId:", msg.userId);
        return true;
    },

    JoinRoom(c, msg) {
        if (c.isHost || c.isPlayer) return false;
        const room = mgr.get(msg.roomId);
        if (!room || room.gameFinished) return false;
        if (typeof msg.userId !== "string" || !msg.userId || room.banned.includes(msg.userId)) return false;
        if (room.password && msg.password !== room.password) return false;
        const existing = room.findByUserId(msg.userId);
        if (existing && existing.role !== "player") return false;
        if (!mgr.hostConnected(room) && !(mgr.hostReconnecting(room) && room.occupiesSeat(existing))) return false;
        c.userId = msg.userId;
        if ((msg.joinType || "player") !== "player") return false; // зрители — позже
        if (room.locked && !existing) return false;
        if (room.isFull() && !room.occupiesSeat(existing)) return false;
        if (!room.connect(c, msg.userId, msg.name || "", "player", "blobcast")) return false;
        c.roomCode = msg.roomId; c.isPlayer = true;
        console.log("[blobcast] игрок вошёл в комнату " + msg.roomId + " (" + (msg.name || "") + ")");
        return true;
    },

    SetRoomBlob(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        room.updateEntity("bc:room", { val: msg.blob });
        room.notify("bc:room", false);
        c.sendBlob({ type: "Result", action: "SetRoomBlob", success: true, roomId: c.roomCode });
        return true;
    },

    SetCustomerBlob(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        const key = "bc:customer:" + msg.customerUserId;
        if (!room.get(key)) {
            // страховка: блоб ещё не создан — создаём с доступом только этому игроку.
            const target = room.findByUserId(msg.customerUserId);
            if (!target) return false;
            room.setEntity("object", key, ["r id:" + target.profileId], { val: {} });
        }
        room.updateEntity(key, { val: msg.blob });
        room.notify(key, false);
        c.sendBlob({ type: "Result", action: "SetCustomerBlob", success: true, roomId: c.roomCode });
        return true;
    },

    LockRoom(c) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        room.locked = true;
        c.sendBlob({ type: "Result", action: "LockRoom", success: true, roomId: c.roomCode });
        return true;
    },

    DestroyRoom(c) {
        const room = c.room;
        if (!c.isHost || !room?.isCurrent(c)) return false;
        c.sendBlob({ type: "Result", action: "DestroyRoom", success: true, roomId: room.code });
        room.close("host-closed");
        return true;
    },

    // --- сессии аудитории/голосований (нужны YDKJ и др.; отвечаем, чтобы хост не висел) ---
    StartSession(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        const opts = msg.options || {};
        if (msg.module === "audience") {
            room.audienceEnabled = true;
            if (!room.get("audience")) room.createEntity("audience/pn-counter", "audience", ["r *"], { count: room.audienceCount || 0 });
            c.sendBlob({ type: "Result", action: "StartSession", module: "audience", name: msg.name, success: true, roomId: c.roomCode, response: { count: room.audienceCount || 0 } });
        } else if (msg.module === "vote") {
            const options = opts.choices || [];
            const choices = Object.assign(Object.create(null), Array.isArray(options) ? Object.fromEntries(options.map((v) => [v, 0])) : options);
            room.createEntity("audience/count-group", msg.name, ["rw role:audience"], { choices });
            c.sendBlob({ type: "Result", action: "StartSession", module: "vote", name: msg.name, success: true, roomId: c.roomCode, response: {} });
        } else if (msg.module === "comment") {
            room.createEntity("audience/text-ring", msg.name, ["rw role:audience"], { elements: [], limit: opts.maxComments || 1000 });
            c.sendBlob({ type: "Result", action: "StartSession", module: "comment", name: msg.name, success: true, roomId: c.roomCode, response: {} });
        } else {
            c.sendBlob({ type: "Result", action: "StartSession", module: msg.module, name: msg.name, success: true, roomId: c.roomCode, response: {} });
        }
        return true;
    },
    GetSessionStatus(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        let response = {};
        if (msg.module === "audience") response = { count: room.audienceCount || 0 };
        else if (msg.module === "vote") { const e = room.entities[msg.name]; response = e ? (e.choices || {}) : {}; }
        else if (msg.module === "comment") { const e = room.entities[msg.name]; response = { comments: e ? e.elements : [] }; }
        c.sendBlob({ type: "Result", action: "GetSessionStatus", module: msg.module, name: msg.name, success: true, roomId: c.roomCode, response });
        return true;
    },
    StopSession(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isHost || !room) return false;
        let response = {};
        if (msg.module === "vote") { const e = room.entities[msg.name]; response = e ? (e.choices || {}) : {}; room.drop(msg.name); }
        else if (msg.module === "comment") { const e = room.entities[msg.name]; response = { comments: e ? e.elements : [] }; room.drop(msg.name); }
        c.sendBlob({ type: "Result", action: "StopSession", module: msg.module, name: msg.name, success: true, roomId: c.roomCode, response });
        return true;
    },

    SendMessageToRoomOwner(c, msg) {
        const room = mgr.get(c.roomCode);
        if (!c.isPlayer || !room) return false;
        if (msg.message?.action === "localbox:set-minigames") return false;
        const self = room.findByUserId(c.userId);
        if (!self || !room.host) return false;
        if (room.muted.has(self.profileId)) return true;
        room.send(self.profileId, room.host.profileId, msg.message);
        return true;
    },
};
