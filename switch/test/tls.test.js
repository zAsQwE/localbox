"use strict";
// HTTPS/WSS of the LocalBox for Switch core: the server signs its own certificate with a LocalBox CA
// (like one copied from the PC) and games that trust that CA connect over TLS.
const { test, after } = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const net = require("node:net");
const https = require("node:https");
const { spawn, spawnSync, execFileSync } = require("node:child_process");
const WebSocket = require(path.join(__dirname, "../../server/node_modules/ws"));

const binary = process.env.LOCALBOX_SWITCH_BINARY || path.join(__dirname, "../build/linux/localbox-switch-test");
const root = fs.mkdtempSync(path.join(os.tmpdir(), "lbx-switch-tls-"));
after(() => fs.rmSync(root, { recursive: true, force: true }));

// A CA like LocalBox's own: RSA 3072, O=LocalBox.
const caCert = path.join(root, "localbox-ca.pem"), caKey = path.join(root, "localbox-ca-key.pem");
execFileSync("openssl", ["req", "-x509", "-newkey", "rsa:3072", "-nodes", "-keyout", caKey, "-out", caCert, "-days", "30",
    "-subj", "/O=LocalBox/CN=LocalBox Local CA test", "-addext", "basicConstraints=critical,CA:TRUE", "-addext", "keyUsage=critical,keyCertSign,cRLSign"],
    { stdio: "ignore" });
const ca = fs.readFileSync(caCert);

function freePort() {
    return new Promise((resolve) => { const s = net.createServer().listen(0, "127.0.0.1", () => { const p = s.address().port; s.close(() => resolve(p)); }); });
}

async function start(url) {
    const http = await freePort(), tls = await freePort();
    let logs = "";
    const child = spawn(binary, ["--port", String(http), "--tls-port", String(tls), "--ca-cert", caCert, "--ca-key", caKey,
        "--cert-dir", path.join(root, "certs"), "--storage", path.join(root, "storage"), "--url", url]);
    child.stdout.on("data", (d) => { logs += d; });
    child.stderr.on("data", (d) => { logs += d; });
    for (let i = 0; i < 300 && !logs.includes("Адрес сервера"); i++) await new Promise((r) => setTimeout(r, 30));
    return { http, tls, child, logs: () => logs, async stop() {
        child.kill("SIGTERM");
        await new Promise((r) => child.once("exit", r));
        // Sanitizer builds (LOCALBOX_SWITCH_BINARY) report memory errors and races into the log.
        assert.doesNotMatch(logs, /AddressSanitizer|LeakSanitizer|ThreadSanitizer|runtime error/, logs.slice(-4000));
    } };
}

function request(port, method, route, body, options = {}) {
    return new Promise((resolve, reject) => {
        const req = https.request({ host: "127.0.0.1", port, method, path: route, ca, servername: "localhost", headers: { "content-type": "application/json" }, ...options }, (res) => {
            let data = "";
            res.on("data", (c) => { data += c; });
            res.on("end", () => resolve({ status: res.statusCode, body: data }));
        });
        req.on("error", reject);
        req.end(body ? JSON.stringify(body) : undefined);
    });
}

test("the server signs its certificate with the LocalBox CA and games connect over HTTPS and WSS", { timeout: 60000 }, async () => {
    const server = await start("127.0.0.1");
    try {
        assert.match(server.logs(), /порт \d+ \(HTTPS\)/, server.logs());
        const leaf = path.join(root, "certs/server.pem");
        // OpenSSL agrees the chain is valid for this IP and for server use.
        const verified = execFileSync("openssl", ["verify", "-CAfile", caCert, "-purpose", "sslserver", "-verify_ip", "127.0.0.1", leaf]).toString();
        assert.match(verified, /OK/);
        const text = execFileSync("openssl", ["x509", "-in", leaf, "-noout", "-text"]).toString();
        assert.match(text, /IP Address:127\.0\.0\.1/);
        assert.match(text, /DNS:ecast\.jackboxgames\.com/);
        assert.match(text, /TLS Web Server Authentication/);

        const created = await request(server.tls, "POST", "/api/v2/rooms", { userId: "h", appTag: "quiplash3" });
        assert.equal(created.status, 200, created.body);
        const { code, token } = JSON.parse(created.body).body;
        const host = new WebSocket(`wss://127.0.0.1:${server.tls}/api/v2/rooms/${code}/play?role=host&user-id=h&host-token=${token}`, ["ecast-v0"], { ca, servername: "localhost" });
        const welcome = await new Promise((resolve, reject) => { host.once("message", (d) => resolve(JSON.parse(d))); host.once("error", reject); });
        assert.equal(welcome.opcode, "client/welcome");
        // A big message both ways over TLS (records split across many reads and writes).
        const val = "x".repeat(3 * 1024 * 1024);
        host.send(JSON.stringify({ seq: 2, opcode: "object/create", params: { key: "big", val, acl: ["r *"] } }));
        const ok = await new Promise((resolve) => host.on("message", (d) => { const m = JSON.parse(d); if (m.re === 2) resolve(m); }));
        assert.equal(ok.opcode, "ok");
        host.send(JSON.stringify({ seq: 3, opcode: "object/get", params: { key: "big" } }));
        const back = await new Promise((resolve) => host.on("message", (d) => { const m = JSON.parse(d); if (m.re === 3) resolve(m); }));
        assert.equal(back.result.val.length, val.length);
        host.close();

        // Without the CA the client refuses, and the server says why. Games refuse during the handshake
        // (a TLS alert), as OpenSSL does; Node would complete it and only then close, so use OpenSSL here.
        await assert.rejects(request(server.tls, "GET", "/api/v2/rooms/" + code, null, { ca: undefined }));
        const refused = spawnSync("openssl", ["s_client", "-connect", `127.0.0.1:${server.tls}`, "-verify_return_error", "-CAfile", "/etc/ssl/certs/ca-certificates.crt"], { input: "", timeout: 5000 });
        assert.match(refused.stdout.toString() + refused.stderr.toString(), /verify error|Verification error/);
        for (let i = 0; i < 50 && !server.logs().includes("[tls]"); i++) await new Promise((r) => setTimeout(r, 20));
        assert.match(server.logs(), /\[tls\] 127\.0\.0\.1: .*не доверяет сертификату/, server.logs());
        // Plain HTTP still serves the phones (the room itself closed when the game left).
        assert.equal((await fetch(`http://127.0.0.1:${server.http}/`)).status, 200);
        assert.equal((await fetch(`http://127.0.0.1:${server.http}/api/v2/rooms/${code}`)).status, 404);
    } finally {
        await server.stop();
    }
});

test("the certificate is reused until the address changes", { timeout: 60000 }, async () => {
    const leaf = path.join(root, "certs/server.pem");
    const before = fs.readFileSync(leaf, "utf8");
    let server = await start("127.0.0.1");
    await server.stop();
    assert.equal(fs.readFileSync(leaf, "utf8"), before, "same address: same certificate");
    server = await start("192.168.50.7");
    await server.stop();
    const text = execFileSync("openssl", ["x509", "-in", leaf, "-noout", "-text"]).toString();
    assert.match(text, /IP Address:192\.168\.50\.7/);
    assert.notEqual(fs.readFileSync(leaf, "utf8"), before);
});

test("without the CA the server still serves phones and explains how to enable HTTPS", { timeout: 30000 }, async () => {
    const http = await freePort();
    let logs = "";
    const child = spawn(binary, ["--port", String(http), "--tls-port", String(await freePort()), "--ca-cert", path.join(root, "missing.pem"),
        "--ca-key", path.join(root, "missing-key.pem"), "--storage", path.join(root, "storage2"), "--url", "127.0.0.1"]);
    child.stdout.on("data", (d) => { logs += d; });
    for (let i = 0; i < 300 && !logs.includes("Адрес сервера"); i++) await new Promise((r) => setTimeout(r, 30));
    assert.match(logs, /HTTPS выключен: нет сертификата CA LocalBox/);
    assert.equal((await fetch(`http://127.0.0.1:${http}/`)).status, 200);
    child.kill("SIGTERM");
    await new Promise((r) => child.once("exit", r));
});

test("without a CA from the PC the device makes its own, and games trusting it connect", { timeout: 60000 }, async () => {
    const own = path.join(root, "own"), cert = path.join(own, "localbox-ca.pem"), key = path.join(own, "localbox-ca-key.pem");
    fs.mkdirSync(own);
    const run = async () => {
        const http = await freePort(), tls = await freePort();
        let logs = "";
        const child = spawn(binary, ["--port", String(http), "--tls-port", String(tls), "--ca-cert", cert, "--ca-key", key, "--make-ca",
            "--cert-dir", path.join(own, "server"), "--storage", path.join(own, "storage"), "--url", "127.0.0.1"]);
        child.stdout.on("data", (d) => { logs += d; });
        child.stderr.on("data", (d) => { logs += d; });
        for (let i = 0; i < 600 && !logs.includes("Адрес сервера"); i++) await new Promise((r) => setTimeout(r, 30));
        return { tls, logs: () => logs, async stop() { child.kill("SIGTERM"); await new Promise((r) => child.once("exit", r)); } };
    };
    let server = await run();
    try {
        const text = execFileSync("openssl", ["x509", "-in", cert, "-noout", "-text"]).toString();
        assert.match(text, /CA:TRUE/);
        assert.match(text, /Certificate Sign/);
        assert.match(text, /Subject: O ?= ?LocalBox, CN ?= ?LocalBox Switch CA/);
        assert.match(execFileSync("openssl", ["verify", "-CAfile", cert, "-purpose", "sslserver", "-verify_hostname", "ecast.jackboxgames.com",
            path.join(own, "server/server.pem")]).toString(), /OK/);
        // A Jackbox game on the Switch: its own host name (redirected to 127.0.0.1), SNI included.
        const res = await request(server.tls, "POST", "/api/v2/rooms", { userId: "h", appTag: "quiplash3" },
            { ca: fs.readFileSync(cert), servername: "ecast.jackboxgames.com", headers: { "content-type": "application/json", host: "ecast.jackboxgames.com" } });
        assert.equal(res.status, 200, res.body);
        assert.equal(JSON.parse(res.body).body.host, "ecast.jackboxgames.com");
    } finally {
        await server.stop();
    }
    // The CA stays the same on the next start (games already trust it).
    const before = fs.readFileSync(cert, "utf8");
    server = await run();
    await server.stop();
    assert.equal(fs.readFileSync(cert, "utf8"), before);
});

