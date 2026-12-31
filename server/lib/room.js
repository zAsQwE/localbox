"use strict";
//
// LocalBox — комнаты и синхронизация сущностей (entity store) протокола Ecast.
// Собственная реализация LocalBox.
//

const u = require("./util.js");
const translate = require("./translate.js");
const textmap = require("./textmap.js");
const ttsPrewarm = require("./tts-prewarm.js");
const images = require("./images.js");
const presenceEvents = new (require("node:events").EventEmitter)();
presenceEvents.setMaxListeners(0);
function emitPresence(room) { presenceEvents.emit("room:" + room.code, room); }
function hostConnected(room) {
    return !!room && !room.closed && room.host?.connected === true && room.host.client?.readyState === 1;
}
function hostReconnecting(room) {
    return !!room && !room.closed && !!room.host?.reconnectTimer;
}

const RECONNECT_GRACE_MS = 20000;
const BLOBCAST_HOST_GRACE_MS = 30000;
const RECONNECT_MESSAGES = new Set([
    "client/send", "echo", "object/echo", "text/echo", "room/lock", "room/unlock", "artifact", "client/kicked", "client/disconnected",
]);
const MAX_PENDING_MESSAGES = 32;
const MAX_PENDING_BYTES = 64 * 1024;

// Хук админ-панели (устанавливается из server.js: mgr.setAdminHook). Событие: {t:"entity"|"drop"|"players", ...}.
let adminHook = null;
function emitAdmin(code, ev) { if (adminHook) { try { adminHook(code, ev); } catch { /* ignore */ } } }

// Тело сущности для отправки клиенту: {key, ...content, version, from}.
function entityContent(e) {
    switch (e.type) {
        case "number": return { val: e.val, restrictions: e.restrictions };
        case "object": return { val: e.val };
        case "text": return { val: e.val };
        case "doodle": return { val: e.val };
        case "text-map": return { root: textmap.root(e.doc) };
        case "image": return images.body(e);
        case "audience/count-group": return { choices: e.choices };
        case "audience/text-ring": return { elements: e.elements };
        case "audience/g-counter": case "audience/pn-counter": return { count: e.count };
        case "stack": return { size: e.elements.length };
        default: return e.val !== undefined ? { val: e.val } : {};
    }
}

class Room {
    constructor(params, serverUrl, games) {
        const g = games || {};
        this.serverUrl = serverUrl;
        this.appTag = params.appTag;
        this.appId = (g.appTags && g.appTags[params.appTag]) || params.appId || params.appTag;
        this.code = params.forceRoomId || u.makeCode();
        if (!params.forceRoomId) while (rooms[this.code]) this.code = u.makeCode();
        this.closed = false;
        this.token = u.makeToken();
        this.locked = false;
        this.gameStarted = false;
        this.gameFinished = false;
        this.webSessionId = u.makeToken();
        this.audienceEnabled = !!params.audienceEnabled;
        this.password = params.password || null;
        this.moderatorPassword = params.moderatorPassword || null;
        const gMax = g.maxPlayers && g.maxPlayers[params.appTag];
        const gMin = g.minPlayers && g.minPlayers[params.appTag];
        this.maxPlayers = Math.min(params.maxPlayers || gMax || 8, gMax || 100);
        this.minPlayers = Math.max(params.minPlayers || gMin || 1, gMin || 0);
        this.hostUserId = params.userId || null;
        this.pc = 0;
        this.nextProfileId = 1;
        this.entities = Object.create(null); // keys may include __proto__ or constructor
        this.host = null;        // {profileId, userId, name, client, connected}
        this.players = Object.create(null);
        this.audienceCount = 0;
        this.banned = [];
        this.createdAt = Date.now();
        this.audienceClients = Object.create(null);
        this._audiencePush = Object.create(null);
        this.blobcast = false;     // true, если хост — старая игра (Blobcast): игрокам нужен bc:customer
        this.muted = new Set();    // profileId заглушённых игроков (админ-мьют) — их правки игнорируются
        this.reconnectGraceMs = RECONNECT_GRACE_MS;
        this.blobcastHostGraceMs = BLOBCAST_HOST_GRACE_MS;
    }

    nextPc() { return this.pc++; }
    startSpeechSession() { ttsPrewarm.start(this); }
    endSpeechSession() { return ttsPrewarm.ended(this); }
    newProfileId() { return this.nextProfileId++; }

    playerCount() {
        return Object.values(this.players).filter((p) => this.occupiesSeat(p)).length;
    }
    isFull() { return this.playerCount() >= this.maxPlayers; }
    occupiesSeat(player) { return player?.role === "player" && !player.released; }

    findByUserId(userId) {
        if (userId == null) return null;
        if (this.host && this.host.userId === userId) return this.host;
        return Object.values(this.players).find((p) => p.userId === userId) || null;
    }
    nameTaken(name) {
        if (this.host && this.host.name === name) return true;
        return Object.values(this.players).some((p) => p.name === name);
    }

    // ---- отправка ----
    _clientOf(profileId) {
        return this._profileOf(profileId)?.client || null;
    }
    _profileOf(profileId) {
        return this.host?.profileId === profileId ? this.host : this.players[profileId];
    }
    _userIdOf(profileId) {
        if (this.host && this.host.profileId === profileId) return this.host.userId;
        return this.players[profileId] ? this.players[profileId].userId : null;
    }
    // ctxUserId — необязательный userId для перевода в Blobcast (по умолчанию = userId получателя).
    sendTo(profileId, msg, re, ctxUserId) {
        const profile = this._profileOf(profileId);
        if (profile?.reconnectTimer) {
            // Состояние сущностей уже приходит в client/welcome. Здесь сохраняются разовые события.
            if (RECONNECT_MESSAGES.has(msg.opcode)) {
                const serialized = JSON.stringify({ msg, ctxUserId });
                if (Buffer.byteLength(serialized) <= MAX_PENDING_BYTES) {
                    const pending = profile.pending ??= [];
                    if (pending.length === MAX_PENDING_MESSAGES) pending.shift();
                    pending.push(serialized);
                }
            }
            return;
        }
        ttsPrewarm.forwarded(this, profileId, msg);
        const c = profile?.client;
        if (!c || c.readyState !== 1) return;
        if (c.server === "blobcast") {
            if (c.isHost && msg.opcode === "client/welcome") {
                c.sendBlob({ type: "Result", action: "CreateRoom", success: true, roomId: this.code });
                return;
            }
            const ev = translate(msg, this.code, ctxUserId !== undefined ? ctxUserId : this._userIdOf(profileId), this.hostUserId);
            if (ev && Object.keys(ev).length) c.sendBlob(ev);
        } else {
            c.sendEcast(msg, re);
        }
    }
    // Тело сущности (для Blobcast-действий) или null.
    get(key) { return this.entities[key] ? this.getBody(key) : null; }
    // client/send между профилями (host<->player). ctxUserId = отправитель (для CustomerMessage).
    send(fromProfileId, toProfileId, body) {
        this.sendTo(toProfileId, { opcode: "client/send", result: { from: fromProfileId, body } }, undefined, this._userIdOf(fromProfileId));
        return true;
    }
    sendToHost(msg, re) { if (this.host && this.host.profileId != null) this.sendTo(this.host.profileId, msg, re); }
    // Разослать всем зрителям (они всегда ecast, без профиля — шлём напрямую).
    sendToAudience(msg) {
        Object.values(this.audienceClients).forEach((c) => {
            if (c && c.readyState === 1) { try { c.sendEcast(msg); } catch { /* закрыт */ } }
        });
    }
    sendToAll(msg) {
        this.sendToHost(msg);
        Object.keys(this.players).forEach((pid) => this.sendTo(Number(pid), msg));
        this.sendToAudience(msg);
    }
    sendByAcl(acl, msg, sendToHost = true, exceptProfileId = null) {
        if (sendToHost) this.sendToHost(msg);
        Object.values(this.players).forEach((p) => {
            if (p.profileId === exceptProfileId) return;
            if (u.aclVisible(acl, p.role, p.profileId)) this.sendTo(p.profileId, msg);
        });
        if (this.audienceCount > 0 && u.aclVisible(acl, "audience", null)) this.sendToAudience(msg);
    }

    // ---- сущности ----
    getBody(key) {
        const e = this.entities[key];
        return Object.assign({ key }, entityContent(e), { version: e.version, from: e.from });
    }
    notify(key, notifyHost, exceptProfileId) {
        const e = this.entities[key];
        if (!e) return;
        const msg = { opcode: e.type, result: this.getBody(key) };
        if (!notifyHost && ["room", "bc:room"].includes(key)) {
            if (e.val?.gameFinished === true || ["PostGame", "GameOver"].includes(e.val?.state)) this.finishGame();
            else if (!this.locked && e.val?.state === "Lobby") this.reopenLobby();
        }
        ttsPrewarm.entity(this, key, e.val, e.from);
        emitAdmin(this.code, { t: "entity", type: e.type, body: msg.result });   // God view: любая правка сущности
        if (notifyHost) this.sendToHost(msg);
        Object.values(this.players).forEach((p) => {
            if (p.profileId === exceptProfileId) return;
            if (u.aclVisible(e.acl, p.role, p.profileId) && u.aclReadable(e.acl, p.role, p.profileId)) this.sendTo(p.profileId, msg);
        });
        // Зрителей уведомляем троттлингом: 100 зрителей × частые правки = шторм, коалесцируем по ключу.
        if (this.audienceCount > 0 && u.aclVisible(e.acl, "audience", null) && u.aclReadable(e.acl, "audience", null))
            this._notifyAudience(key);
    }
    // Коалесцирующая рассылка сущности зрителям (не чаще ~7 раз/сек на ключ).
    _notifyAudience(key) {
        if (this._audiencePush[key]) return;
        this._audiencePush[key] = setTimeout(() => {
            delete this._audiencePush[key];
            const e = this.entities[key];
            if (!e || this.audienceCount === 0) return;
            if (u.aclVisible(e.acl, "audience", null) && u.aclReadable(e.acl, "audience", null))
                this.sendToAudience({ opcode: e.type, result: this.getBody(key) });
        }, 150);
    }

    createEntity(type, key, aclRaw, content) {
        if (this.entities[key] && this.entities[key].doc) this.entities[key].doc.destroy();
        this.entities[key] = Object.assign(
            { type, acl: u.parseAcl(aclRaw != null ? aclRaw : ["r *"]), version: 1, from: null },
            content
        );
        return true;
    }
    setEntity(type, key, aclRaw, content) {
        const prev = this.entities[key];
        const version = prev ? prev.version + 1 : 1;
        // ACL: если явно не задан при set — СОХРАНЯЕМ прежний (иначе сброс на "r *" делает
        // приватные сущности вроде audiencePlayer видимыми игрокам → игра считает игрока зрителем).
        const acl = aclRaw != null ? u.parseAcl(aclRaw)
            : (prev ? prev.acl : u.parseAcl(["r *"]));
        if (prev && prev.doc) prev.doc.destroy();
        this.entities[key] = Object.assign(
            { type, acl, version, from: null },
            content
        );
        return true;
    }
    updateEntity(key, content, fromProfileId) {
        const e = this.entities[key];
        if (!e) return false;
        Object.assign(e, content);
        e.version += 1;
        e.from = fromProfileId != null ? fromProfileId : e.from;
        return true;
    }
    incrementEntity(key, times, fromProfileId) {
        const e = this.entities[key];
        if (!e || e.type !== "number") return false;
        const step = times != null ? times : ((e.restrictions && e.restrictions.increment) || 1);
        if (!Number.isFinite(step) || !Number.isFinite(e.val) || !Number.isFinite(e.val + step)) return false;
        e.val += step;
        if (e.restrictions && e.restrictions.min !== undefined && e.val < e.restrictions.min) e.val = e.restrictions.min;
        if (e.restrictions && e.restrictions.max !== undefined && e.val > e.restrictions.max) e.val = e.restrictions.max;
        e.version += 1; e.from = fromProfileId != null ? fromProfileId : e.from;
        return true;
    }
    decrementEntity(key, times, fromProfileId) {
        const e = this.entities[key];
        if (!e || e.type !== "number") return false;
        const step = times != null ? times : ((e.restrictions && e.restrictions.increment) || 1);
        if (!Number.isFinite(step) || !Number.isFinite(e.val) || !Number.isFinite(e.val - step)) return false;
        e.val -= step;
        if (e.restrictions && e.restrictions.max !== undefined && e.val > e.restrictions.max) e.val = e.restrictions.max;
        if (e.restrictions && e.restrictions.min !== undefined && e.val < e.restrictions.min) e.val = e.restrictions.min;
        e.version += 1; e.from = fromProfileId != null ? fromProfileId : e.from;
        return true;
    }
    drop(key) {
        const e = this.entities[key];
        if (e && e.type === "image") images.remove(e);
        if (e && e.doc) e.doc.destroy();
        clearTimeout(this._audiencePush[key]);
        delete this._audiencePush[key];
        delete this.entities[key];
        emitAdmin(this.code, { t: "drop", key });
    }

    // ---- админ-действия (читы) ----
    kick(profileId, ban, reason = "admin") {
        const p = this.players[profileId];
        if (!p) return false;
        if (ban && p.userId && this.banned.indexOf(p.userId) === -1) this.banned.push(p.userId);
        clearTimeout(p.reconnectTimer);
        p.reconnectTimer = null;
        p.pending = null;
        try { this.sendTo(profileId, { opcode: "room/exit", result: { cause: ban ? 4 : 5, localboxReason: "kicked" } }); } catch { /* ignore */ }
        delete this.players[profileId];
        try { if (p.client) p.client.close(1000); } catch { /* ignore */ }
        if (!this.blobcast) this.sendToHost({ opcode: "client/kicked", result: { id: profileId, role: p.role, reason, banned: !!ban } });
        this.announceDeparture(p, true);
        this.muted.delete(profileId);
        emitAdmin(this.code, { t: "players" });
        return true;
    }
    setMute(profileId, on) { if (on) this.muted.add(profileId); else this.muted.delete(profileId); return true; }
    renamePlayer(profileId, name) {
        const p = this.players[profileId];
        if (!p || !name) return false;
        p.name = name;
        const profile = { id: profileId, roles: {} }; profile.roles[p.role] = { name };
        this.sendToHost({ opcode: "client/connected", result: { id: profileId, userId: p.userId, name, role: p.role, reconnect: true, profile } });
        return true;
    }

    // ---- text-map (совместный текст, CRDT Yjs) ----
    createTextMap(key, aclRaw, initialText) {
        this.entities[key] = {
            type: "text-map",
            acl: u.parseAcl(aclRaw != null ? aclRaw : ["rw *"]),
            version: 1, from: null,
            doc: textmap.create(initialText),
        };
        return true;
    }
    syncTextMap(key, b64, fromProfileId) {
        const e = this.entities[key];
        if (!e || e.type !== "text-map") return false;
        const ok = textmap.applyUpdate(e.doc, b64);
        if (!ok) return false;
        e.version += 1; e.from = fromProfileId != null ? fromProfileId : e.from;
        return ok;
    }
    getTextMap(key, wantText) {
        const e = this.entities[key];
        if (!e || e.type !== "text-map") return null;
        const body = wantText ? textmap.text(e.doc) : { root: textmap.root(e.doc) };
        return Object.assign({ key }, body, { version: e.version, from: e.from });
    }

    // ---- подключение / отключение ----
    // Возвращает welcome-объект (или null при неуспехе, тогда уже отправлена ошибка через client.sendError).
    connect(client, userId, name, role, server = "ecast") {
        if (this.closed || (this.gameFinished && role !== "host")) return false;
        const previous = role === "host" ? this.host : (role === "audience" ? null : this.findByUserId(userId));
        if (previous && previous.role !== role) return false;
        const oldClient = previous && previous.client;
        const quietReturn = !!previous?.reconnectTimer;
        if (quietReturn) {
            clearTimeout(previous.reconnectTimer);
            previous.reconnectTimer = null;
        }
        client.room = this;
        client.roomCode = this.code;
        client.userId = userId;
        client.role = role;
        client.isHost = role === "host";
        client.server = server;
        if (role === "host" && server === "blobcast") this.blobcast = true;
        const reconnect = role === "host" ? !!(this.host && this.host.everConnected) : !!this.findByUserId(userId);
        let profileId, self;

        if (role === "host") {
            if (!this.host) this.host = {};
            profileId = this.host.profileId != null ? this.host.profileId : this.newProfileId();
            self = this.host;
            Object.assign(self, { profileId, userId, name: "", role: "host", client, connected: true, everConnected: true });
        } else if (role === "audience") {
            this.audienceCount++;
            this.audienceClients[client.id] = client;
            profileId = null; self = null;
        } else {
            const existing = this.findByUserId(userId);
            if (existing) {
                profileId = existing.profileId; self = existing;
                self.client = client; self.connected = true;
                self.released = false;
                self.departureAnnounced = false;
                name = self.name;
            } else {
                if (this.nameTaken(name)) { let i = 2; while (this.nameTaken(name + i)) i++; name = name + i; }
                profileId = this.newProfileId();
                self = { profileId, userId, name, role, client, connected: true, banned: false };
                this.players[profileId] = self;
                // Blobcast-игра: у каждого игрока свой блоб bc:customer:<userId> (виден только ему) —
                // создаём для ЛЮБОГО игрока такой комнаты, как бы он ни подключился.
                if (this.blobcast || server === "blobcast") this.setEntity("object", "bc:customer:" + userId, ["r id:" + profileId], { val: {} });
            }
        }

        client.profileId = profileId;
        if (oldClient && oldClient !== client) { try { oldClient.close(1000); } catch { /* closed */ } }

        // видимые сущности
        const entities = Object.create(null);
        Object.keys(this.entities).forEach((key) => {
            const e = this.entities[key];
            if (role === "host" || u.aclVisible(e.acl, role, profileId)) {
                const body = role === "host" || u.aclReadable(e.acl, role, profileId)
                    ? this.getBody(key) : { key, version: e.version, from: e.from };
                entities[key] = [e.type, body, { locked: !!e.locked || (role !== "host" && u.aclLockedFor(e.acl, role, profileId)) }];
            }
        });

        // список присутствующих (here) и профиль (profile)
        let here = null, profile = null;
        if (role !== "audience") {
            here = {};
            const roster = [];
            if (this.host && this.host.profileId != null) roster.push(this.host);
            Object.values(this.players).forEach((p) => { if (!p.released) roster.push(p); });
            roster.forEach((p) => {
                const node = { id: p.profileId, roles: {} };
                node.roles[p.role] = {};
                if ((role === "player" || role === "moderator") && (p.role === "player" || p.role === "moderator")) node.roles[p.role].name = p.name;
                if (p.banned) node.banned = {};
                if (p.profileId === profileId) profile = node;
                else here[String(p.profileId)] = node;
            });
        }

        const welcome = {
            opcode: "client/welcome",
            result: {
                id: profileId, name, secret: role === "host" ? this.token : userId,
                reconnect, deviceId: "", entities, here, profile,
            },
        };
        if (role === "audience") client.sendEcast(welcome);
        else this.sendTo(profileId, welcome);
        if (client.server === "blobcast" && role === "player") {
            for (const key of ["bc:room", "bc:customer:" + userId]) {
                const blob = this.get(key);
                if (blob) this.sendTo(profileId, { opcode: "object", result: blob });
            }
        }
        const pending = self?.pending || [];
        if (self) self.pending = null;
        for (const serialized of pending) {
            const { msg, ctxUserId } = JSON.parse(serialized);
            this.sendTo(profileId, msg, undefined, ctxUserId);
        }

        // оповестить остальных
        if (role === "host") {
            const m = { opcode: "client/connected", result: { id: profileId, role, reconnect, profile } };
            Object.values(this.players).forEach((p) => this.sendTo(p.profileId, m));
            for (const p of Object.values(this.players)) if (p.released) this.announceDeparture(p);
        } else if (role !== "audience" && !quietReturn) {
            this.sendToHost({ opcode: "client/connected", result: { id: profileId, userId, name, role, reconnect, profile } });
        }
        emitAdmin(this.code, { t: "players" });   // обновить ростер в админ-панели
        if (role === "host") emitPresence(this);
        return true;
    }

    announceDeparture(player, removed = false) {
        if (player.departureAnnounced || !(hostConnected(this) || (removed && hostReconnecting(this)))) return;
        this.sendTo(this.host.profileId, { opcode: "client/disconnected", result: { id: player.profileId, role: player.role } }, undefined, player.userId);
        player.departureAnnounced = true;
    }

    leaveSeat(player) {
        clearTimeout(player.reconnectTimer);
        player.reconnectTimer = null;
        player.pending = null;
        delete this.players[player.profileId];
        this.muted.delete(player.profileId);
        this.announceDeparture(player, true);
    }

    disconnect(client, explicit = false) {
        if (this.closed) return;
        if (this.host && this.host.client === client) {
            if (explicit) return this.close();
            const host = this.host;
            host.connected = false;
            host.client = null;
            const grace = this.blobcast ? this.blobcastHostGraceMs : this.reconnectGraceMs;
            host.reconnectTimer = setTimeout(() => this.close(), grace);
            host.reconnectTimer.unref();
            emitPresence(this);
            emitAdmin(this.code, { t: "players" });
            return;
        }
        const p = Object.values(this.players).find((x) => x.client === client);
        if (p) {
            p.connected = false; p.client = null;
            if (explicit) this.leaveSeat(p);
            else {
                p.reconnectTimer = setTimeout(() => {
                    p.reconnectTimer = null;
                    p.pending = null;
                    p.released = true;
                    this.announceDeparture(p);
                    emitAdmin(this.code, { t: "players" });
                }, this.reconnectGraceMs);
                p.reconnectTimer.unref();
            }
            emitAdmin(this.code, { t: "players" });
            return;
        }
        if (this.audienceClients[client.id]) {
            delete this.audienceClients[client.id];
            this.audienceCount = Math.max(0, this.audienceCount - 1);
        }
    }

    isCurrent(client) {
        if (this.closed) return false;
        if (client.role === "audience") return this.audienceClients[client.id] === client;
        return this._clientOf(client.profileId) === client;
    }

    finishGame() {
        if (this.closed || this.gameFinished) return;
        this.gameFinished = true;
        this.endSpeechSession();
        emitPresence(this);
        const exit = { opcode: "room/exit", result: { cause: 5, localboxReason: "game-ended" } };
        for (const player of Object.values(this.players)) {
            const client = player.client;
            this.sendTo(player.profileId, exit);
            this.leaveSeat(player);
            client?.close(1000);
        }
        this.sendToAudience(exit);
        for (const client of Object.values(this.audienceClients)) client.close(1000);
        emitAdmin(this.code, { t: "players" });
    }

    reopenLobby() {
        if (!this.gameFinished) return;
        this.gameFinished = false;
        this.gameStarted = false;
        this.webSessionId = u.makeToken();
        emitPresence(this);
    }

    close(reason = "host-left") {
        if (this.closed) return;
        this.closed = true;
        this.closeReason = reason;
        const profiles = [...Object.values(this.players), ...(this.host ? [this.host] : [])];
        for (const p of profiles) {
            clearTimeout(p.reconnectTimer);
            p.reconnectTimer = null;
            p.pending = null;
        }
        images.closeRoom(this);
        ttsPrewarm.close(this);
        if (rooms[this.code] === this) delete rooms[this.code];
        emitPresence(this);
        this.sendToAll({ opcode: "room/exit", result: { cause: 5, localboxReason: reason } });
        const clients = [...profiles.map((p) => p.client), ...Object.values(this.audienceClients)];
        profiles.forEach((p) => { p.client = null; p.connected = false; });
        this.audienceClients = Object.create(null);
        this.audienceCount = 0;
        Object.values(this._audiencePush).forEach(clearTimeout);
        this._audiencePush = Object.create(null);
        Object.values(this.entities).forEach((e) => { if (e.doc) e.doc.destroy(); });
        clients.forEach((c) => { try { if (c) c.close(1000); } catch { /* closed */ } });
    }
}

// ---- менеджер комнат ----
const rooms = Object.create(null);
module.exports = {
    Room,
    rooms,
    get: (code) => rooms[code],
    add: (room) => { if (rooms[room.code] && rooms[room.code] !== room) rooms[room.code].close(); rooms[room.code] = room; emitPresence(room); return room; },
    remove: (code) => { if (rooms[code]) rooms[code].close(); },
    list: () => Object.values(rooms),
    setAdminHook: (fn) => { adminHook = fn; },
    hostConnected,
    hostReconnecting,
    onPresence: (code, listener) => {
        const key = "room:" + code;
        presenceEvents.on(key, listener);
        return () => presenceEvents.off(key, listener);
    },
};
