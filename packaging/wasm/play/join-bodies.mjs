// Someone joins after enemies have died and their bodies have gone, when dropped guns lie in the slots those had: node join-bodies.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, joinLive, check } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const alive = m => [...m.values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200));
try {
    await startLobby(web); await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); await host.hook('Invul', 1); await sleep(300);
    const start = await host.things(), foes = alive(start), first = foes.slice(0, 24), then = foes.slice(24, 60);
    for (const f of first) await host.hook('Hurt', f.i, 1000, 1);
    const t = Date.now(); let gone = []; while (Date.now() - t < 45000) { await sleep(500); const now = await host.things(); gone = first.filter(f => { const x = now.get(f.i); return !x || x.guid !== f.guid; }); if (gone.length >= first.length - 2) break; }
    note(`${gone.length} of ${first.length} bodies gone after ${((Date.now() - t) / 1000).toFixed(0)} s`);
    for (const f of then) await host.hook('Hurt', f.i, 1000, 1); await sleep(1500);
    const slots = new Set(gone.map(f => f.i)), h = await host.things(), inSlots = [...h.values()].filter(x => slots.has(x.i) && x.guid >= 0x10000 && x.type === 5);
    note(`${then.length} more killed; dropped things: ${[...h.values()].filter(x => x.guid >= 0x10000 && x.type === 5).length}, ${inSlots.length} of them in the slot of a body that's gone`);
    await joinLive(join, 'JoinTest'); await join.shrink(); await join.quiet(); await host.waitLog(/has joined the game/, 40000); await sleep(2500);
    await check('after the join', host, join); const [a, b] = [await host.things(), await join.things()], has = (m, g) => [...m.values()].some(x => x.guid === g);
    note(`of the ${inSlots.length} in such a slot, the host still has ${inSlots.filter(x => has(a, x.guid)).length} and the joiner ${inSlots.filter(x => has(b, x.guid)).length}`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
