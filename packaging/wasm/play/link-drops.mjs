// For 5 s nothing the host sends over the direct link arrives, then the link drops. Does the joiner still learn what happened? node link-drops.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, check } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const alive = m => [...m.values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200)), look = x => !x ? 'gone' : x.flags & 0x80000 ? 'taken' : x.type === 2 ? (x.hp > 0 && !(x.flags & 0x200) ? 'alive' : 'dead') : x.type === 9 ? 'dead' : 'there';
try {
    await startLobby(web); await campaign(host, join); await host.hook('Invul', 1); await sleep(1500); await check('before', host, join);
    const hl = host.log.length, jl = join.log.length, before = await host.things(), foes = alive(before).slice(0, 6), items = [...before.values()].filter(x => x.type === 5 && !(x.flags & 0x80200)).slice(0, 4);
    note('direct link: ' + await host.page.evaluate(() => { const p = Module.jkNet.peers[2]; if (!p || !p.open) return 'none'; p.dc.send = () => {}; if (p.pos) p.pos.send = () => {}; return 'up; from now on nothing the host sends over it arrives'; }));
    for (const f of foes) await host.hook('Hurt', f.i, 1000, 1); for (const x of items) { await host.hook('GoTo', x.i, 0.02); await sleep(150); }
    await sleep(3500); note('kept on the host, by message id (r: with a resend number): ' + await host.page.evaluate(() => { const h = {}, p = Module.jkNet.peers[2]; for (const k of (p.kept || []).filter(k => performance.now() - k.at < 4300)) { const d = new DataView(k.bytes.buffer, k.bytes.byteOffset, k.bytes.byteLength), id = d.getUint16(8, true) + (d.getUint16(10, true) ? 'r' : ''); const o = h[id] = h[id] || { n: 0, things: {} }; o.n++; o.things[d.getInt32(12, true)] = 1; } return Object.entries(h).map(([k, o]) => `${k}: ${o.n} of ${Object.keys(o.things).length}`).join(', '); })); await join.page.evaluate(() => Module.jkNet.hostLinkDown(Module.jkNet.peers[1], 'test')); note('the link drops');
    await sleep(9000); const [h, j] = [await host.things(), await join.things()], by = (m, g) => [...m.values()].find(x => x.guid === g);
    const wrong = [...foes, ...items].filter(x => look(by(h, x.guid)) !== look(by(j, x.guid))); note(`of ${foes.length} enemies killed and ${items.length} items taken meanwhile, ${wrong.length} are still wrong for the joiner: ${wrong.map(x => `${x.tmpl}#${x.guid} ${look(by(j, x.guid))}`).join(', ')}`);
    await check('after', host, join); for (const [p, k] of [[host, hl], [join, jl]]) for (const l of p.log.slice(k).filter(l => /direct|link|again/i.test(l)).slice(0, 6)) note(`   [${p.name}] ${l.trim().slice(0, 150)}`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); }
for (const p of [host, join]) if (p.browser) await p.close(); stopLobby(); process.exit(0);
