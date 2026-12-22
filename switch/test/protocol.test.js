"use strict";
// Integration test of the LocalBox for Switch server core (Linux build): the binary runs on a
// free port; Node WebSocket clients play the game (host) and the phones (players, audience).
//   node --test switch/test/
const { test, before, after } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const net = require("node:net");
const { spawn } = require("node:child_process");
const WebSocket = require(path.join(__dirname, "../../server/node_modules/ws"));

const binary = process.env.LOCALBOX_SWITCH_BINARY || path.join(__dirname, "../build/linux/localbox-switch-test");
let child, base, port, root, logs = "";

function freePort() {
    return new Promise((resolve) => { const s = net.createServer().listen(0, "127.0.0.1", () => { const p = s.address().port; s.close(() => resolve(p)); }); });
}

before(async () => {
    assert.ok(fs.existsSync(binary), "build first: cmake -S switch -B switch/build/linux && cmake --build switch/build/linux");
    root = fs.mkdtempSync(path.join(os.tmpdir(), "lbx-switch-"));
    const client = path.join(root, "client");
    fs.mkdirSync(path.join(client, "main/pp9/quiplash3"), { recursive: true });
    fs.writeFileSync(path.join(client, "index.html"),
        '<script src="https://ecast.jackboxgames.com/app.js" integrity="sha384-abc" crossorigin></script>' +
        "<script>if (window.location.hostname === 'jackbox.tv') go(); var c={scheme: 'wss', host: 'ecast.jackboxgames.com'};</script>");
    fs.writeFileSync(path.join(client, "main/pp9/quiplash3/app.js"), "connect('wss://ecast.jackboxgames.com/api/v2/rooms')");
    fs.writeFileSync(path.join(client, "main/sound.mp3"), Buffer.alloc(1000, 7));
    fs.writeFileSync(path.join(client, "main/big.bin"), Buffer.alloc(24 * 1024 * 1024, 1));
    fs.writeFileSync(path.join(client, "main/large.js"), "connect('wss://ecast.jackboxgames.com/api/v2/rooms');\n".repeat(70000));
    fs.writeFileSync(path.join(root, "secret.txt"), "secret");
    port = await freePort();
    base = `http://127.0.0.1:${port}`;
    child = spawn(binary, ["--port", String(port), "--client", client, "--storage", path.join(root, "storage"),
        "--url", `127.0.0.1:${port}`, "--games", path.join(__dirname, "../../server/games.json")]);
    child.stdout.on("data", (d) => { logs += d; });
    child.stderr.on("data", (d) => { logs += d; });
    for (let i = 0; i < 100 && !logs.includes("Адрес сервера"); i++) await new Promise((r) => setTimeout(r, 30));
    assert.match(logs, /Адрес сервера/);
});

after(async () => {
    if (child) { child.kill("SIGTERM"); await new Promise((r) => child.once("exit", r)); }
    fs.rmSync(root, { recursive: true, force: true });
    // Sanitizer builds (LOCALBOX_SWITCH_BINARY) report memory errors and races into the server log.
    assert.doesNotMatch(logs, /AddressSanitizer|LeakSanitizer|ThreadSanitizer|runtime error/, logs.slice(-4000));
});

const post = (route, body) => fetch(base + route, { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(body) });

// A WebSocket with a message inbox: next(opcode) waits for the next message with that opcode.
function connect(code, query) {
    const ws = new WebSocket(`ws://127.0.0.1:${port}/api/v2/rooms/${code}/play?${new URLSearchParams(query)}`, ["ecast-v0"]);
    const inbox = [], waiters = [];
    let seq = 1;
    ws.on("message", (data) => {
        const msg = JSON.parse(data);
        const i = waiters.findIndex((w) => w.match(msg));
        if (i >= 0) waiters.splice(i, 1)[0].resolve(msg); else inbox.push(msg);
    });
    const api = {
        ws,
        opened: new Promise((resolve, reject) => { ws.once("open", resolve); ws.once("error", reject); }),
        closed: new Promise((resolve) => ws.once("close", (c) => resolve(c))),
        next(match, timeout = 3000) {
            const fn = typeof match === "string" ? (m) => m.opcode === match : match;
            const i = inbox.findIndex(fn);
            if (i >= 0) return Promise.resolve(inbox.splice(i, 1)[0]);
            return new Promise((resolve, reject) => {
                const w = { match: fn, resolve };
                waiters.push(w);
                setTimeout(() => { const k = waiters.indexOf(w); if (k >= 0) { waiters.splice(k, 1); reject(new Error("timeout waiting for " + match + "; inbox: " + JSON.stringify(inbox))); } }, timeout);
            });
        },
        async call(opcode, params) {
            const s = seq++;
            ws.send(JSON.stringify({ seq: s, opcode, params }));
            return api.next((m) => m.re === s);
        },
    };
    return api;
}

async function room(appTag = "quiplash3", extra = {}) {
    const res = await post("/api/v2/rooms", { userId: "host-user", appTag, ...extra });
    assert.equal(res.status, 200);
    const { body } = await res.json();
    const host = connect(body.code, { role: "host", name: "", "user-id": "host-user", "host-token": body.token });
    await host.opened;
    const welcome = await host.next("client/welcome");
    return { ...body, host, welcome };
}

test("web client is served with Jackbox hosts pointed at this server", async () => {
    const page = await (await fetch(base + "/")).text();
    assert.ok(page.includes(`http://127.0.0.1:${port}/app.js`), page);
    assert.ok(!page.includes("integrity"), "integrity attribute removed");
    assert.ok(page.includes(`window.location.hostname === '127.0.0.1'`), page);
    assert.ok(page.includes("scheme: 'ws'"), page);
    // Both layouts (pp9/quiplash3 and pp9-quiplash3) reach the same file.
    const nested = await (await fetch(base + "/main/pp9-quiplash3/app.js")).text();
    assert.equal(nested, `connect('ws://127.0.0.1:${port}/api/v2/rooms')`);
    const spa = await fetch(base + "/some/route");
    assert.equal(spa.status, 200);
    for (const bad of ["/../secret.txt", "/%2e%2e/secret.txt", "/.hidden", "/main/..%2F..%2Fsecret.txt"])
        assert.notEqual(await (await fetch(base + bad)).text(), "secret", bad);
    const range = await fetch(base + "/main/sound.mp3", { headers: { range: "bytes=10-19" } });
    assert.equal(range.status, 206);
    assert.equal(range.headers.get("content-range"), "bytes 10-19/1000");
    assert.equal((await range.arrayBuffer()).byteLength, 10);
});

test("large browser bundles stream while an existing game room stays alive", async () => {
    const r = await room();
    const prefix = `connect('ws://127.0.0.1:${port}/api/v2/rooms');\n`;
    const bundles = await Promise.all(Array.from({ length: 3 }, async () => {
        const response = await fetch(base + "/main/large.js");
        assert.equal(response.status, 200);
        assert.match(response.headers.get("content-type"), /javascript/);
        return response.text();
    }));
    for (const content of bundles) assert.equal(content, prefix.repeat(70000));
    assert.equal((await fetch(base + "/main/large.js", { method: "HEAD" })).headers.get("content-length"), String(Buffer.byteLength(bundles[0])));
    const partial = await fetch(base + "/main/large.js", { headers: { range: "bytes=0-63" } });
    assert.equal(partial.status, 206);
    assert.equal(await partial.text(), bundles[0].slice(0, 64));
    const reply = await r.host.call("object/create", { key: "still-alive", val: 42, acl: ["r *"] });
    assert.equal(reply.opcode, "ok");
    assert.equal((await (await fetch(base + "/api/v2/rooms/" + r.code)).json()).body.code, r.code);
    r.host.ws.close();
});

test("rooms: create, look up, wrong host token refused", async () => {
    assert.equal((await post("/api/v2/rooms", { appTag: "x" })).status, 400);
    const r = await room();
    assert.equal(r.welcome.result.secret, r.token);
    const info = await (await fetch(base + "/api/v2/rooms/" + r.code)).json();
    assert.equal(info.body.code, r.code);
    assert.equal(info.body.appTag, "quiplash3");
    assert.equal((await fetch(base + "/api/v2/rooms/ZZZZZ")).status, 404);
    const intruder = connect(r.code, { role: "host", "user-id": "x", "host-token": "wrong" });
    const error = await intruder.next("error");
    assert.equal(error.result.code, 1002);
    await intruder.closed;
    r.host.ws.close();
});

test("players join, entities follow their ACL, locks and kicks work", async () => {
    const r = await room();
    const alice = connect(r.code, { role: "player", name: "Alice", "user-id": "alice" });
    const aliceWelcome = await alice.next("client/welcome");
    const joined = await r.host.next("client/connected");
    assert.equal(joined.result.name, "Alice");
    const bob = connect(r.code, { role: "player", name: "Alice", "user-id": "bob" });
    const bobWelcome = await bob.next("client/welcome");
    assert.equal(bobWelcome.result.name, "Alice2", "duplicate names get a number");
    await r.host.next("client/connected");

    assert.equal((await r.host.call("object/create", { key: "secret", val: { a: 1 }, acl: ["r id:" + aliceWelcome.result.id] })).opcode, "ok");
    const seen = await alice.next((m) => m.opcode === "object" && m.result.key === "secret");
    assert.deepEqual(seen.result.val, { a: 1 });
    assert.equal((await bob.call("object/get", { key: "secret" })).result.code, 2023, "bob cannot read alice's entity");

    await r.host.call("text/create", { key: "answer:" + aliceWelcome.result.id, val: "", acl: ["rw id:" + aliceWelcome.result.id] });
    await alice.next((m) => m.opcode === "text");
    assert.equal((await alice.call("text/update", { key: "answer:" + aliceWelcome.result.id, val: "привет" })).opcode, "ok");
    const update = await r.host.next((m) => m.opcode === "text" && m.result.val === "привет");
    assert.equal(update.result.from, aliceWelcome.result.id);
    assert.equal((await bob.call("text/update", { key: "answer:" + aliceWelcome.result.id, val: "x" })).result.code, 2028);
    assert.equal((await alice.call("lock", { key: "answer:" + aliceWelcome.result.id })).opcode, "ok");
    assert.equal((await alice.call("text/update", { key: "answer:" + aliceWelcome.result.id, val: "again" })).result.code, 2028);

    await r.host.call("number/create", { key: "score", val: 1, increment: 2, max: 4, acl: ["rw *"] });
    await alice.call("number/increment", { key: "score" });
    await alice.call("number/increment", { key: "score" });
    const score = await r.host.call("number/get", { key: "score" });
    assert.equal(score.result.val, 4, "max restriction");

    await r.host.call("client/kick", { id: bobWelcome.result.id, ban: true });
    assert.equal((await bob.next("room/exit")).result.cause, 4);
    await bob.closed;
    const back = connect(r.code, { role: "player", name: "Bob", "user-id": "bob" });
    assert.equal((await back.next("error")).result.code, 2023, "banned player cannot return");
    r.host.ws.close();
    assert.equal((await alice.next("room/exit")).result.cause, 5, "host leaving closes the room");
    await alice.closed;
});

test("live drawings, stacks and audience votes", async () => {
    const r = await room();
    await r.host.call("room/start-audience", {});
    const p = connect(r.code, { role: "player", name: "Painter", "user-id": "painter" });
    const w = await p.next("client/welcome");
    await r.host.call("doodle/create", { key: "pic", live: true, acl: ["rw id:" + w.result.id, "r role:host"] });
    await p.call("doodle/stroke", { key: "pic", points: [{ x: 1, y: 2 }], color: "#000" });
    const line = await r.host.next("doodle/line");
    assert.deepEqual(line.result.val.points, [{ x: 1, y: 2 }]);

    await r.host.call("stack/create", { key: "debate", acl: ["r *"] });
    await r.host.call("stack/pushbulk", { key: "debate", vals: ["a", "b", "c"] });
    const peek = await p.call("stack/peek", { key: "debate", size: 2 });
    assert.deepEqual(peek.result.vals, ["c", "b"]);

    const viewer = connect(r.code, { role: "audience" });
    await viewer.next("client/welcome");
    await r.host.call("audience/count-group/create", { name: "vote", options: ["yes", "no"] });
    assert.equal((await viewer.call("audience/count-group/increment", { name: "vote", vote: "yes" })).opcode, "ok");
    const counts = await r.host.call("audience/count-group/get", { name: "vote" });
    assert.deepEqual(counts.result.choices, { yes: 1, no: 0 });
    const roomAudience = await r.host.call("room/get-audience", {});
    assert.equal(roomAudience.result.connections, 1);
    r.host.ws.close();
    await viewer.closed;
});

test("speech returns playable audio, Dodo Re Mi renders are refused instead of hanging", async () => {
    const r = await room("rapbattle");
    const speech = await (await post("/tts/generate", { text: "Привет, это LocalBox" })).json();
    assert.equal(speech.success, true);
    const audio = await fetch(speech.url.replace(/^http:\/\/[^/]+/, base));
    assert.equal(audio.status, 200);
    assert.equal(audio.headers.get("content-type"), "audio/wav");
    assert.equal(Buffer.from(await audio.arrayBuffer()).toString("ascii", 0, 4), "RIFF");
    assert.equal((await r.host.call("external-request/create", { key: "render:1", service: "render", payload: {} })).opcode, "ok");
    const render = await r.host.next((m) => m.opcode === "external-request");
    assert.equal(render.result.val.status, "error");
    r.host.ws.close();
});

test("bad input does not break the server", async () => {
    const r = await room();
    r.host.ws.send("not json");
    assert.equal((await r.host.next("error")).result.code, 2001);
    r.host.ws.send(JSON.stringify({ seq: 9, opcode: "object/create" }));
    assert.equal((await r.host.next((m) => m.re === 9)).result.code, 2004);
    assert.equal((await r.host.call("number/create", { key: "n", val: "x" })).result.code, 2004);
    assert.equal((await r.host.call("object/create", { key: "o", acl: "rw *" })).result.code, 2004);
    const raw = net.connect(port, "127.0.0.1");
    await new Promise((resolve) => raw.once("connect", resolve));
    raw.resume();   // read to the end, or Node never reports close
    raw.end("GARBAGE\r\n\r\n");
    await new Promise((resolve) => raw.once("close", resolve));
    assert.equal((await fetch(base + "/api/v2/rooms/" + r.code)).status, 200, "server still answers");
    r.host.ws.close();
});

test("40 phones and a big download at once: nobody waits for anybody", { timeout: 20000 }, async () => {
    const r = await room("loadtest", { maxPlayers: 50 });
    // A big file is being downloaded slowly (paused reader) while the game runs.
    const slow = net.connect(port, "127.0.0.1");
    await new Promise((resolve) => slow.once("connect", resolve));
    slow.write("GET /main/big.bin HTTP/1.1\r\nHost: x\r\n\r\n");
    slow.pause();
    const phones = await Promise.all(Array.from({ length: 40 }, async (_, i) => {
        const phone = connect(r.code, { role: "player", name: "P" + i, "user-id": "p" + i });
        await phone.next("client/welcome");
        return phone;
    }));
    const started = Date.now();
    assert.equal((await r.host.call("object/create", { key: "round", val: { n: 1 }, acl: ["r *"] })).opcode, "ok");
    await Promise.all(phones.map((phone) => phone.next((m) => m.opcode === "object" && m.result.key === "round")));
    assert.ok(Date.now() - started < 2000, "everyone got the update quickly");
    const whole = await fetch(base + "/main/big.bin");
    assert.equal((await whole.arrayBuffer()).byteLength, 24 * 1024 * 1024);
    slow.destroy();
    r.host.ws.close();
    await Promise.all(phones.map((phone) => phone.closed));
});
