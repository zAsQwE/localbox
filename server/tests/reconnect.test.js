"use strict";

const { test } = require("node:test");
const assert = require("node:assert/strict");
const { EventEmitter } = require("node:events");
const { setTimeout: delay } = require("node:timers/promises");
const rooms = require("../lib/room.js");
const ecast = require("../lib/ws.js");
const blobcast = require("../lib/blobcast-ws.js");
const keepSocket = require("../lib/socket-keepalive.js");

class Socket extends EventEmitter {
    readyState = 1;
    messages = [];

    send(frame) { this.messages.push(frame); }
    close(code = 1006) {
        if (this.readyState === 3) return;
        this.readyState = 3;
        this.emit("close", code);
    }
    request(opcode, params) { this.emit("message", JSON.stringify({ opcode, params, seq: 1 })); }
    blob(message) { this.emit("message", "5:::" + JSON.stringify({ name: "msg", args: [message] })); }
    packets() { return this.messages.map((frame) => JSON.parse(frame)); }
    blobPackets() { return this.messages.filter((frame) => frame.startsWith("5:::")).map((frame) => JSON.parse(frame.slice(4)).args[0]); }
}

function join(room, userId, options = {}) {
    const socket = new Socket();
    ecast(socket, room.code, { role: "player", name: userId, "user-id": userId, ...options });
    return socket;
}

function ecastRoom(t, options = {}) {
    const room = rooms.add(new rooms.Room({ userId: "host", appTag: "test", ...options }, "localhost"));
    t.after(() => room.close());
    const host = join(room, "host", { role: "host", "host-token": room.token });
    return { room, host };
}

test("player returns to the same reserved seat and receives current state before pending messages", (t) => {
    const { room, host } = ecastRoom(t, { maxPlayers: 1, password: "room" });
    const player = join(room, "player", { password: "room" });
    const id = player.profileId;
    const seen = host.messages.length;
    player.close();
    assert.equal(room.isFull(), true);
    assert.equal(host.messages.length, seen);
    assert.equal(join(room, "other", { password: "room" }).packets()[0].result.code, 2010);

    host.request("object/create", { key: "round", acl: ["r *"], val: { round: 2 } });
    for (let i = 0; i < 33; i++) host.request("client/send", { to: id, body: i });
    const hostMessages = host.messages.length;
    const back = join(room, "changed", { id: String(id), secret: "player" });
    assert.equal(back.profileId, id);
    const [welcome, ...pending] = back.packets();
    assert.equal(welcome.result.name, "player");
    assert.deepEqual(welcome.result.entities.round[1].val, { round: 2 });
    assert.deepEqual(pending.map(({ opcode, result }) => [opcode, result.body]),
        Array.from({ length: 32 }, (_, i) => ["client/send", i + 1]));
    assert.equal(host.messages.length, hostMessages);
});

test("an expired seat frees its slot and an explicit player exit frees it immediately", async (t) => {
    const { room, host } = ecastRoom(t, { maxPlayers: 1 });
    room.reconnectGraceMs = 5;
    const player = join(room, "first");
    player.close();
    await delay(15);
    assert.equal(room.isFull(), false);
    assert.equal(host.packets().filter((message) => message.opcode === "client/disconnected").length, 1);
    const second = join(room, "second");
    assert.equal(join(room, "first").packets()[0].result.code, 2010);
    second.close(4000);
    assert.equal(room.isFull(), false);
    assert.equal(join(room, "first").profileId, player.profileId);
});

test("a paused Ecast room admits returning players and closes on explicit exit or timeout", async (t) => {
    const { room, host } = ecastRoom(t);
    const player = join(room, "player");
    const hostId = host.profileId;
    host.close();
    assert.equal(rooms.hostReconnecting(room), true);
    assert.equal(join(room, "new").packets()[0].result.code, 2013);
    player.close();
    const back = join(room, "player");
    assert.equal(back.profileId, player.profileId);
    back.request("client/send", { to: hostId, body: "answer during host pause" });

    const returned = join(room, "host", { role: "host", "host-token": room.token });
    assert.equal(returned.profileId, hostId);
    assert.equal(rooms.hostReconnecting(room), false);
    assert.deepEqual(returned.packets().map((message) => message.opcode), ["client/welcome", "client/send"]);
    returned.request("room/exit", {});
    assert.equal(rooms.get(room.code), undefined);
    assert.equal(back.packets().at(-1).opcode, "room/exit");

    const abandoned = ecastRoom(t);
    abandoned.room.reconnectGraceMs = 5;
    abandoned.host.close();
    await delay(15);
    assert.equal(rooms.get(abandoned.room.code), undefined);
});

test("Blobcast resumes the paused host on the same address and confirms before sending pending messages", (t) => {
    const create = { action: "CreateRoom", userId: "host", appId: "fixture-game" };
    function open(peer) {
        const socket = new Socket();
        socket._socket = { remoteAddress: peer };
        blobcast(socket);
        t.after(() => socket.close());
        return socket;
    }

    const host = open("127.0.0.1");
    host.blob(create);
    const room = host.room;
    t.after(() => room.close());
    const sameCode = { ...create, options: { forceRoomId: room.code } };
    const other = open("127.0.0.1");
    other.blob(sameCode);
    assert.equal(room.host.client, host);
    const player = join(room, "player");
    host.close();
    open("127.0.0.2").blob(sameCode);
    assert.equal(rooms.hostReconnecting(room), true);
    player.request("client/send", { to: host.profileId, body: "answer" });
    other.blob(sameCode);
    assert.equal(room.host.client, other);
    const [confirmation, message] = other.blobPackets();
    assert.equal(confirmation.action, "CreateRoom");
    assert.equal(confirmation.roomId, room.code);
    assert.equal(message.event, "CustomerMessage");
    assert.equal(message.message, "answer");
});

test("a silent socket starts the player reconnect window after two unanswered pings", async (t) => {
    const { room } = ecastRoom(t);
    const player = join(room, "player");
    let pings = 0;
    player.ping = () => { if (++pings === 1) player.emit("pong"); };
    player.terminate = () => player.close();
    const closed = new Promise((resolve) => player.once("close", resolve));
    const guard = setTimeout(() => player.close(4000), 2000);
    t.after(() => clearTimeout(guard));
    keepSocket(player, 15);
    await closed;
    assert.equal(pings, 3);
    assert.ok(room.players[player.profileId].reconnectTimer);
});

test("a finished game clears browser seats while the host can reopen its lobby", (t) => {
    const { room, host } = ecastRoom(t, { maxPlayers: 2 });
    const player = join(room, "player");
    const other = join(room, "other");
    const previousSession = room.webSessionId;
    host.request("game/started", {});
    host.request("room/lock", {});
    host.request("game/ended", {});
    for (const guest of [player, other]) {
        assert.deepEqual(guest.packets().at(-1).result, { cause: 5, localboxReason: "game-ended" });
        assert.equal(guest.readyState, 3);
    }
    assert.equal(room.playerCount(), 0);
    assert.equal(room.gameFinished, true);
    assert.equal(rooms.get(room.code), room);
    assert.equal(join(room, "late").packets()[0].result.code, 2013);

    host.request("room/unlock", {});
    assert.equal(room.gameFinished, false);
    assert.notEqual(room.webSessionId, previousSession);
    const next = join(room, "next");
    host.request("room/exit", {});
    assert.equal(next.packets().at(-1).result.localboxReason, "host-closed");
    assert.equal(rooms.get(room.code), undefined);
});
