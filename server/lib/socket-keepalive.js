"use strict";

// Some network failures leave TCP open. Two unanswered WebSocket pings put the seat on pause.
module.exports = function keepSocket(client, intervalMs = 15000) {
    let unanswered = 0;
    let lastTick = performance.now();
    client.on("pong", () => { unanswered = 0; });
    const timer = setInterval(() => {
        if (client.readyState !== 1) return clearInterval(timer);
        const now = performance.now();
        // A suspended server did not give the peer a chance to answer in this process.
        if (now - lastTick > intervalMs * 2) unanswered = 0;
        lastTick = now;
        if (unanswered === 2) return client.terminate();
        unanswered++;
        client.ping();
    }, intervalMs);
    timer.unref();
    client.once("close", () => clearInterval(timer));
};
