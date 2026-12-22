// How much memory each player's browser takes, level by level: node memory.mjs <web> 2,3,n,... [solo]
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, hostCampaign, toLevel, until } from './steps.mjs'; import { execSync } from 'node:child_process';
const web = process.argv[2], levels = (process.argv[3] || '2,3').split(',').map(x => x === 'n' ? x : Number(x)), solo = process.argv[4] === 'solo', host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const tree = root => { const rows = execSync('ps -eo pid,ppid,rss,args').toString().split('\n').slice(1).map(l => l.trim().match(/^(\d+)\s+(\d+)\s+(\d+)\s+(.*)$/)).filter(Boolean).map(m => ({ pid: +m[1], ppid: +m[2], rss: +m[3] / 1024, args: m[4] })); const out = {}; const walk = pid => { for (const r of rows.filter(r => r.ppid === pid)) { const k = (r.args.match(/--type=([a-z-]+)/) || [])[1] || 'other'; out[k] = (out[k] || 0) + r.rss; walk(r.pid); } }; walk(root); return out; };
async function mem(p) { const t = tree(p.browser.process().pid), m = await p.page.evaluate(() => ({ wasm: (window.HEAPU8 || window.HEAP8 || Module.HEAPU8 || { length: 0 }).length / 1048576, js: performance.memory ? performance.memory.usedJSHeapSize / 1048576 : 0, tex: window.__tex ? window.__tex.size : -1, texmb: window.__tex ? [...window.__tex.values()].reduce((a, b) => a + b, 0) / 1048576 : -1, buf: window.__buf ? window.__buf.size : -1 })); return `page ${Math.round(t.renderer || 0)} MB, graphics ${Math.round(t['gpu-process'] || 0)} MB, engine heap ${Math.round(m.wasm)} MB, js ${Math.round(m.js)} MB, textures ${m.tex} (${Math.round(m.texmb)} MB), buffers ${m.buf}`; }
// Counts the textures that are alive, and their size.
const count = p => p.page.evaluateOnNewDocument(() => {
    const P = WebGL2RenderingContext.prototype, T = window.__tex = new Map(), B = window.__buf = new Set(); let bound = null; const un = new Map(); let unit = 0;
    const o = {}; for (const f of ['createTexture', 'deleteTexture', 'bindTexture', 'texImage2D', 'activeTexture', 'createBuffer', 'deleteBuffer']) o[f] = P[f];
    P.createTexture = function() { const t = o.createTexture.call(this); T.set(t, 0); return t; }; P.deleteTexture = function(t) { T.delete(t); return o.deleteTexture.call(this, t); };
    P.activeTexture = function(u) { unit = u; return o.activeTexture.call(this, u); }; P.bindTexture = function(k, t) { un.set(unit, t); return o.bindTexture.call(this, k, t); };
    P.texImage2D = function(...a) { const t = un.get(unit); if (t && a[1] === 0 && a.length >= 9) T.set(t, a[3] * a[4] * 4 * 1.33); return o.texImage2D.apply(this, a); };
    P.createBuffer = function() { const b = o.createBuffer.call(this); B.add(b); return b; }; P.deleteBuffer = function(b) { B.delete(b); return o.deleteBuffer.call(this, b); };
});
const launch = Player.prototype.launch; Player.prototype.launch = async function() { const r = await launch.call(this); await count(this); return r; };
try {
    await startLobby(web); if (solo) { await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); } else await campaign(host, join);
    const show = async l => { note(`${l}\n      host: ${await mem(host)}` + (solo ? '' : `\n      guest: ${await mem(join)}`)); };
    await sleep(1500); await show('level 1');
    for (const n of levels) {
        if (solo) { const b = await host.state(); await host.hook('EndLevel', 1); const r = await until(host, 'done with it', s => s.gui === 9 || (s.gui === 5 && s.level && s.level !== b.level), 15000); if (r && r.gui === 9 && n !== 'n') await host.hook('Next', n); const t = Date.now(); while (Date.now() - t < 30000) { const s = await host.state(); if (s.gui === 5 && s.level !== b.level) break; if (s.gui === 9) { const st = s.stage[0]; if (st === 1) await host.click(565, 440); else if (st === 2) await host.click(555, 445); else if (st === 3) await host.click(470, 297); else if (!(s.ready & 1)) await host.click(320, 450); } await sleep(600); } await sleep(2500); await show(`level ${n} (${(await host.state()).level})`); continue; }
        const r = await toLevel(host, join, n, { natural: n === 'n' }); await sleep(2500); await show(`level ${n} (${r.level})`);
    }
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
