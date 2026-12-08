// A JK Zone lobby on this computer, for trying the desktop build's JK Zone
// connection (src/Platform/Networking/JKZone) and its probe without the
// real site: tristamus' jkdf2mp-bb-server lobby itself (cloudflare/src/lobby.js,
// its Lobby Durable Object), run in Node.js on that repository's own
// stand-ins for the Cloudflare runtime (cloudflare/test/cfstub.mjs), behind a
// plain WebSocket server. The room chat is on (CHAT=1).
//
//   node tools/jkzone/local_lobby.mjs --lobby-src /path/to/jkdf2mp-bb-server [--port 8787]
//
// then, for the game: set OPENJKDF2_JKZONE=ws://127.0.0.1:8787/relay, or type
// that address in the join screen's address box with JK Zone picked; for the
// probe: jkzone_probe --lobby ws://127.0.0.1:8787/relay status
//
// Not the real thing: no TLS, no TURN, no match record; alarms run on a timer.
// Needs Node.js 22 or newer. No packages to install.

import crypto from "node:crypto";
import http from "node:http";
import path from "node:path";
import { register } from "node:module";
import { pathToFileURL } from "node:url";

const args = process.argv.slice(2);
const opt = (name, def) => {
    const i = args.indexOf(name);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : def;
};
const src = opt("--lobby-src", process.env.JKZONE_LOBBY_SRC || "");
const port = Number(opt("--port", "8787"));
const verbose = args.includes("--verbose");
if (!src) {
    console.error("usage: node local_lobby.mjs --lobby-src /path/to/jkdf2mp-bb-server [--port 8787] [--verbose]");
    process.exit(2);
}
const cf = path.resolve(src, "cloudflare");
const stubUrl = pathToFileURL(path.join(cf, "test", "cfstub.mjs")).href;
register("data:text/javascript," + encodeURIComponent(`
export async function resolve(specifier, context, next) {
    if (specifier === "cloudflare:workers")
        return { url: ${JSON.stringify(stubUrl)}, shortCircuit: true };
    const r = await next(specifier, context);
    return r.url.endsWith(".js") ? { ...r, format: "module" } : r;
}`));
const { FakeStorage, FakeCtx } = await import(stubUrl);
const { Lobby } = await import(pathToFileURL(path.join(cf, "src", "lobby.js")).href);

const realLog = console.log;
console.log = (...a) => {
    if (verbose)
        realLog(...a);
};

const env = { SITE: "", MOVED_FROM: "", CHAT: "1", CHAT_MOD_KEY: "0123456789abcdef0123456789abcdef",
              CHAT_EXIT_WAIT_MS: "200", CHAT_WHO_MS: "0" };
const storage = new FakeStorage();
const ctx = new FakeCtx(storage, []);
const lobby = new Lobby(ctx, env);
await ctx.ready;

// The lobby's alarm, which Cloudflare would run.
setInterval(async () => {
    if (storage.alarm && Date.now() >= storage.alarm) {
        storage.alarm = null;
        try {
            await lobby.alarm();
        } catch (e) {
            realLog("alarm:", e);
        }
    }
}, 250);

// --- A minimal WebSocket server (RFC 6455): text, binary, ping, close.
function frame(opcode, payload) {
    const len = payload.length;
    let head;
    if (len < 126) {
        head = Buffer.from([0x80 | opcode, len]);
    } else if (len < 65536) {
        head = Buffer.alloc(4);
        head[0] = 0x80 | opcode;
        head[1] = 126;
        head.writeUInt16BE(len, 2);
    } else {
        head = Buffer.alloc(10);
        head[0] = 0x80 | opcode;
        head[1] = 127;
        head.writeBigUInt64BE(BigInt(len), 2);
    }
    return Buffer.concat([head, payload]);
}

let nextConn = 1;
const server = http.createServer((req, res) => {
    res.writeHead(200, { "content-type": "text/plain" });
    res.end("A local JK Zone lobby. Connect a WebSocket to /relay.\n");
});

server.on("upgrade", async (req, sock) => {
    const key = req.headers["sec-websocket-key"];
    if (!key || !req.url.startsWith("/relay")) {
        sock.destroy();
        return;
    }
    const accept = crypto.createHash("sha1").update(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
    sock.write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
               `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
    sock.setNoDelay(true);
    const id = nextConn++;
    const ip = "127.0.0." + (1 + (id % 200));
    const log = (...a) => { if (verbose) realLog(`[${id}]`, ...a); };

    await lobby.fetch(new Request("https://lobby.local" + req.url, { headers: { "CF-Connecting-IP": ip } }));
    const ws = ctx.sockets.at(-1);
    const send = data => {
        if (sock.destroyed)
            return;
        if (typeof data === "string") {
            log("<<", data.slice(0, 160));
            sock.write(frame(1, Buffer.from(data, "utf8")));
        } else {
            const b = Buffer.from(data instanceof ArrayBuffer ? new Uint8Array(data) : data);
            log("<< binary", b.length);
            sock.write(frame(2, b));
        }
    };
    for (const line of ws.take())
        send(line);
    ws.send = function (data) {
        if (this.closed)
            throw new Error("closed");
        send(data);
    };
    const origClose = ws.close.bind(ws);
    ws.close = (code, reason) => {
        origClose(code, reason);
        if (!sock.destroyed) {
            const b = Buffer.alloc(2);
            b.writeUInt16BE(code || 1000, 0);
            sock.write(frame(8, Buffer.concat([b, Buffer.from(String(reason || ""), "utf8")])));
            sock.end();
        }
    };

    let buf = Buffer.alloc(0);
    let parts = [], partOp = 0;
    let closed = false;
    const closeOnce = async (code) => {
        if (closed)
            return;
        closed = true;
        log("closed", code);
        try {
            ws.closed = ws.closed || [code, ""];
            await lobby.webSocketClose(ws, code, "", true);
        } catch (e) {
            realLog("close:", e);
        }
    };
    sock.on("data", async chunk => {
        buf = Buffer.concat([buf, chunk]);
        for (;;) {
            if (buf.length < 2)
                return;
            const fin = (buf[0] & 0x80) !== 0, op = buf[0] & 0x0f;
            const masked = (buf[1] & 0x80) !== 0;
            let len = buf[1] & 0x7f, at = 2;
            if (len === 126) {
                if (buf.length < 4)
                    return;
                len = buf.readUInt16BE(2);
                at = 4;
            } else if (len === 127) {
                if (buf.length < 10)
                    return;
                len = Number(buf.readBigUInt64BE(2));
                at = 10;
            }
            const maskAt = at;
            if (masked)
                at += 4;
            if (buf.length < at + len)
                return;
            let payload = Buffer.from(buf.subarray(at, at + len));
            if (masked)
                for (let i = 0; i < payload.length; i++)
                    payload[i] ^= buf[maskAt + (i & 3)];
            buf = buf.subarray(at + len);
            if (op === 8) {
                if (!sock.destroyed) {
                    sock.write(frame(8, payload.subarray(0, 2)));
                    sock.end();
                }
                await closeOnce(payload.length >= 2 ? payload.readUInt16BE(0) : 1005);
                return;
            }
            if (op === 9) {
                sock.write(frame(10, payload));
                continue;
            }
            if (op === 10)
                continue;
            if (op === 1 || op === 2) {
                partOp = op;
                parts = [payload];
            } else if (op === 0) {
                parts.push(payload);
            }
            if (!fin)
                continue;
            const whole = Buffer.concat(parts);
            parts = [];
            try {
                if (partOp === 1) {
                    const text = whole.toString("utf8");
                    log(">>", text.slice(0, 160));
                    await lobby.webSocketMessage(ws, text);
                } else {
                    log(">> binary", whole.length);
                    await lobby.webSocketMessage(ws, whole.buffer.slice(whole.byteOffset, whole.byteOffset + whole.length));
                }
            } catch (e) {
                realLog("message:", e);
            }
        }
    });
    sock.on("close", () => closeOnce(1006));
    sock.on("error", () => closeOnce(1006));
});

server.listen(port, "127.0.0.1", () => {
    realLog(`local JK Zone lobby at ws://127.0.0.1:${port}/relay (chat on)`);
});
