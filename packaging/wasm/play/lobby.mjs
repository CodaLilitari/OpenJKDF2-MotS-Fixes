// A small stand-in for jediknight.zone's lobby: serves a web build and speaks
// the relay's protocol as stdComm_WSRelay.c describes it, for playing the real
// game in local browsers. Nothing leaves the computer.
//   node lobby.mjs <web folder> [port] [--no-campaign-field] [--no-links] [--hold]
//   --no-campaign-field: a lobby that says nothing of campaigns; --no-links: one that offers no direct links
//   --hold: keeps the seat of a player whose connection was lost for 30 s
import http from 'node:http'; import { readFileSync, existsSync, statSync } from 'node:fs'; import { join, extname, normalize } from 'node:path'; import { randomBytes } from 'node:crypto';
import { WebSocketServer } from 'ws';
const args = process.argv.slice(2), opts = new Set(args.filter(a => a.startsWith('--'))), [web, port = '8080'] = args.filter(a => !a.startsWith('--'));
const MIME = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.css': 'text/css', '.png': 'image/png', '.jpg': 'image/jpeg', '.svg': 'image/svg+xml', '.json': 'application/json', '.webp': 'image/webp' };
const T0 = Date.now(), say = (...a) => console.log(((Date.now() - T0) / 1000).toFixed(1).padStart(6), ...a);
const server = http.createServer((q, r) => {
    let p = normalize(decodeURIComponent(q.url.split('?')[0])).replace(/^([/\\])+/, ''); if (!p) p = 'index.html';
    const f = join(web, p);
    if (!f.startsWith(normalize(web)) || !existsSync(f) || !statSync(f).isFile()) { r.writeHead(404); return r.end(); }
    r.writeHead(200, { 'content-type': MIME[extname(f)] || 'application/octet-stream', 'cache-control': 'no-store', 'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'credentialless' }); r.end(readFileSync(f));
});
const wss = new WebSocketServer({ server, maxPayload: 1 << 23 }), rooms = new Map(), watchers = new Set(); let lastRoom = 0;
const tell = (ws, s) => { if (ws && ws.readyState === 1) ws.send(s); };
function entry(hex) {
    const b = Buffer.from(hex.slice(0, 480), 'hex'), w = (o, n) => { let s = b.subarray(o, o + n * 2).toString('utf16le'); const z = s.indexOf('\0'); return z < 0 ? s : s.slice(0, z); };
    const c = (o, n) => { const s = b.subarray(o, o + n).toString('latin1'), z = s.indexOf('\0'); return z < 0 ? s : s.slice(0, z); };
    return { max: b.readInt32LE(16), name: w(24, 32), episode: c(88, 32), map: c(120, 32), password: w(152, 32), session: b.readInt32LE(216), mode: b.readInt32LE(228), rank: b.readInt32LE(236), jkcp: /^(?:.*)4a4b4350/i.test(hex.slice(480)) };
}
const players = r => 1 + [...r.peers.values()].filter(p => p.in).length;
function status() {
    const games = [...rooms.entries()].map(([id, r]) => { const e = entry(r.entry), g = { id, name: e.name, game: r.game, map: e.map, episode: e.episode, mod: '', locked: !!(e.session & 0x400), players: players(r), max: e.max, names: [], net: r.net, rank: e.rank, mode: e.mode, spect: 1, feed: r.host.wantsFeed ? 1 : 0, watching: r.viewers?.size || 0 }; if (!opts.has('--no-campaign-field')) g.campaign = e.jkcp ? 1 : 0; if (r.live) g.live = r.live; return g; });
    return 'status ' + Buffer.from(JSON.stringify({ now: Date.now(), lobby: { jk1: [], mots: [] }, games })).toString('base64');
}
const changed = () => { const s = status(); for (const w of watchers) tell(w, s); };
function leave(ws, why) {
    const { room, id } = ws; if (!room) return; ws.room = 0; const r = rooms.get(room); if (!r) return;
    if (id === 1) { if (r.host !== ws) return; for (const p of r.peers.values()) tell(p.ws, 'host-left'); for (const v of r.viewers || []) tell(v, 'feed ended room ended'); rooms.delete(room); say(`room ${room} closed (${why})`); }
    else if (r.peers.get(id)?.ws === ws) { r.peers.delete(id); tell(r.host, `peer-left ${id}`); say(`player ${id} left room ${room} (${why})`); }
    changed();
}
// --hold: the seat of a socket that closed without leave is kept for 30 s, and the room is told, as the game's notes on its lobby say.
function hold(ws) {
    const id = ws.room, r = rooms.get(id); if (!r) return false; const seat = ws.id === 1 ? r : r.peers.get(ws.id); if (!seat || (ws.id === 1 ? r.host : seat.ws) !== ws) return true; // somebody took it over already
    say(`${ws.id === 1 ? 'the host' : 'player ' + ws.id} of room ${id} lost the lobby; the seat is held`); if (ws.id === 1) { for (const p of r.peers.values()) tell(p.ws, 'host-lost'); } else tell(r.host, `peer-lost ${ws.id}`);
    setTimeout(() => { if ((ws.id === 1 ? r.host : r.peers.get(ws.id)?.ws) === ws) leave(ws, 'nobody took the seat back'); }, 30000); return true;
}
// Watching: each player's game sends what it sends everyone to /feed/<room>?up=<token>;
// a watching page gets it from /feed/<room>, from the host's next picture on.
const tokens = new Map();
function feed(ws, u) {
    const id = Number(u.pathname.split('/')[2]), r = rooms.get(id), up = u.searchParams.get('up'); ws.on('error', () => {});
    if (!r) return ws.close(4001); r.viewers = r.viewers || new Set(); r.ups = r.ups || new Map();
    if (up) {
        const seat = tokens.get(up); if (!seat) return ws.close(4001); r.ups.set(seat, ws); ws.on('close', () => { if (r.ups.get(seat) === ws) r.ups.delete(seat); });
        ws.on('message', (d, bin) => { if (!bin) return; const p = d.subarray(1), h = Buffer.alloc(10); h.writeUInt32LE(6 + p.length, 0); h.writeUInt32LE(Date.now() - T0, 4); h[8] = d[0]; h[9] = seat; const rec = Buffer.concat([h, p]); r.fed = (r.fed || 0) + 1; if (d[0] === 1) r.keys = (r.keys || 0) + 1; for (const v of r.viewers) { if (d[0] === 1) v.started = true; if (v.started && v.readyState === 1) v.send(rec); } });
        return;
    }
    r.viewers.add(ws); say(`room ${id}: someone watches (${r.viewers.size})`); tell(ws, 'feed 0'); tell(ws, 'feed waiting');
    askFeeds(id); const h = r.ups.get(1); if (h) tell(h, 'key');
    ws.on('close', () => { r.viewers.delete(ws); say(`room ${id}: a watcher left (${r.fed || 0} pieces, ${r.keys || 0} pictures sent)`); });
}
function askFeeds(id) { const r = rooms.get(id); if (!r || !r.viewers?.size) return; const give = (ws, seat) => { if (r.ups?.get(seat)) return; const t = randomBytes(16).toString('hex'); tokens.set(t, seat); tell(ws, `feed ${id} ${t}`); }; give(r.host, 1); for (const [seat, p] of r.peers) if (p.in) give(p.ws, seat); }
wss.on('connection', (ws, req) => {
    const u = new URL(req.url, 'http://x'); if (u.pathname.startsWith('/feed/')) return feed(ws, u);
    ws.net = Number(new URL(req.url, 'http://x').searchParams.get('net')) || 0; ws.game = 'jk1';
    tell(ws, 'ice ' + Buffer.from('[]').toString('base64')); tell(ws, 'lobby feed' + (opts.has('--no-links') ? '' : ' links'));
    ws.on('error', () => {}); ws.on('close', () => { watchers.delete(ws); if (!opts.has('--hold') || !hold(ws)) leave(ws, 'socket closed'); });
    ws.on('message', (data, bin) => {
        const r = rooms.get(ws.room);
        if (bin) {
            if (!r || data.length < 8) return; const b = Buffer.from(data), to = b.readUInt32LE(4);
            const target = ws.id === 1 || to > 1 ? r.peers.get(to)?.ws : r.host; if (ws.id !== 1) b.writeUInt32LE(ws.id, 0);
            r.relayed = (r.relayed || 0) + 1; if (target && target !== ws && target.readyState === 1) target.send(b); return;
        }
        const s = data.toString(), [op, a, b, c] = s.split(' ');
        if (op === 'ping') return tell(ws, 'pong');
        if (op === 'watch') { watchers.add(ws); return tell(ws, status()); }
        if (op === 'hello') { ws.game = a; return; }
        if (op === 'list') return tell(ws, 'list' + [...rooms.entries()].filter(([, r]) => r.game === a && r.net === ws.net).map(([id, r]) => ` ${id} ${players(r)} ${r.entry}`).join(''));
        if (op === 'host') { const id = ++lastRoom, key = randomBytes(16).toString('hex'); rooms.set(id, { host: ws, key, entry: a, peers: new Map(), net: ws.net, game: /^(jkm)/i.test(entry(a).episode) ? 'mots' : ws.game }); ws.room = id; ws.id = 1; const e = entry(a); say(`room ${id}: "${e.name}" ${e.episode} ${e.map} mode 0x${e.mode.toString(16)}${e.jkcp ? ' JKCP' : ''} (${a.length / 2} bytes)`); tell(ws, `seat ${id} 1 ${key}`); tell(ws, `hosted ${id}`); return changed(); }
        if (op === 'update' && r && ws.id === 1) { const was = entry(r.entry), e = entry(a); if (was.map !== e.map || was.mode !== e.mode || was.jkcp !== e.jkcp) say(`room ${ws.room} now ${e.episode} ${e.map} mode 0x${e.mode.toString(16)}${e.jkcp ? ' JKCP' : ''}`); r.entry = a; return changed(); }
        if (op === 'join') { const R = rooms.get(Number(a)); if (!R) return tell(ws, 'error gone'); if (R.net !== ws.net) return tell(ws, 'error version'); let id = 2; while (R.peers.has(id)) id++; const key = randomBytes(16).toString('hex'); ws.room = Number(a); ws.id = id; R.peers.set(id, { ws, key, in: false }); tell(ws, `seat ${a} ${id} ${key}`); tell(R.host, `peer-joined ${id}`); return; }
        if (op === 'welcome' && r && ws.id === 1) { const p = r.peers.get(Number(a)); if (p) { p.in = true; say(`player ${a} welcomed to room ${ws.room}`); tell(p.ws, `welcome ${a} ${b}`); askFeeds(ws.room); changed(); } return; }
        if (op === 'signal' && r) return tell(Number(a) === 1 ? r.host : r.peers.get(Number(a))?.ws, `signal ${ws.id} ${b}`);
        if (op === 'leave') return leave(ws, 'left');
        if (op === 'rejoin') { const p = rooms.get(Number(a))?.peers.get(Number(b)); if (p && p.key === c) { p.ws = ws; ws.room = Number(a); ws.id = Number(b); tell(ws, `rejoined ${a} ${b}`); if (opts.has('--hold')) tell(rooms.get(ws.room).host, `peer-back ${ws.id}`); say(`player ${b} of room ${a} is back`); } return; }
        if (op === 'rehost') { const R = rooms.get(Number(a)); if (R && R.key === b) { R.host = ws; ws.room = Number(a); ws.id = 1; if (c) R.entry = c; tell(ws, `rehosted ${a}`); if (opts.has('--hold')) for (const p of R.peers.values()) tell(p.ws, 'host-back'); say(`the host of room ${a} is back`); } return; }
        if (op === 'feed') { if (!ws.wantsFeed) say(`${ws.id === 1 ? 'the host' : 'player ' + ws.id} of room ${ws.room} offers its match to watch`); ws.wantsFeed = true; changed(); return askFeeds(ws.room); }
        ws.seen = ws.seen || new Set(); if (!ws.seen.has(op)) { ws.seen.add(op); if (!['look', 'spectate', 'chat'].includes(op)) say(`${ws.room ? (ws.id === 1 ? 'the host' : 'player ' + ws.id) + ' of room ' + ws.room : 'someone'} also says: ${s.slice(0, 90)}`); }
    });
});
server.listen(Number(port), '127.0.0.1', () => say(`serving ${web} on http://127.0.0.1:${port}/`));
