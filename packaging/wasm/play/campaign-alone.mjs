// The guest goes ahead alone: do the enemies there wake up, and go for them? node campaign-alone.mjs <web> <level,level,...>
//   EACH: how many places the guest goes to in each level (8). DIED=1: after dying once.
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '1').split(',').map(Number), each = Number(process.env.EACH || 8), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const SEEN = 0x100000; // what was on a player's own screen
try {
    await startLobby(web); await campaign(host, join); let missed = 0;
    for (const n of levels) {
        await host.hook('NoEnd', 0); if (n > 1) await toLevel(host, join, n); await sleep(1500); for (const p of [host, join]) await p.hook('Invul', 1); await host.hook('NoEnd', 1);
        const s = await host.state(), me = s.players.find(p => p.name === 'JoinTest'), at = s.players.find(p => p.name === 'HostTest').pos, minds = await host.minds(), far = t => Math.hypot(...t.pos.map((v, i) => v - at[i]));
        if (process.env.DIED) {
            const hp = async () => (await join.state()).players.find(p => p.name === 'JoinTest').hp; await join.hook('Invul', 0); await join.hook('Hurt', me.idx, 1000, 1); await sleep(4000); const dead = await hp(); await join.page.mouse.move(join.w / 2, join.h / 2);
            for (let i = 0; i < 12 && await hp() <= 0; i++) { await join.page.mouse.down(); await sleep(150); await join.page.mouse.up(); await sleep(900); }
            await join.hook('Invul', 1); note(`      the guest died (health ${dead}) and is back with ${await hp()}; the host's copy has ${(await host.state()).players.find(p => p.name === 'JoinTest').hp}`);
        }
        const guid = [...(await host.things()).values()].find(t => t.i === me.idx).guid, foes = [...(await join.things()).values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & (0x80200 | SEEN)) && minds.get(t.guid)?.awake === 0).sort((a, b) => far(b) - far(a)), after = new Set(); let places = 0;
        const target = async () => { for (const [g, m] of await host.minds()) if (m.target === guid) after.add(g); };
        for (const foe of foes) {
            if (places >= each) break; if ((await join.things()).get(foe.i)?.flags & SEEN) continue;
            if (!await join.hook('GoTo', foe.i, 1)) continue; places++; for (let i = 0; i < 12; i++) { await sleep(250); await target(); }
        }
        await sleep(1500); await target(); const now = await host.minds(), own = await join.things(), seen = foes.filter(t => own.get(t.i)?.guid === t.guid && own.get(t.i).flags & SEEN && now.has(t.guid)), late = seen.filter(t => !now.get(t.guid).awake), unseen = foes.filter(t => !(own.get(t.i)?.flags & SEEN) && now.has(t.guid));
        missed += late.length; note(`level ${n} (${s.level}): the guest went to ${places} places and saw ${seen.length} of ${foes.length} who were asleep: ${seen.length - late.length} woke, and ${seen.filter(t => after.has(t.guid)).length} went for them. Of the ${unseen.length} others ${unseen.filter(t => !now.get(t.guid).awake).length} sleep on.`);
        for (const t of late.slice(0, 12)) note(`      ${t.tmpl}#${t.guid}, ${far(t).toFixed(0)} from the host: SLEEPS ON`); if (process.env.SHOTS) await join.shot('L' + n);
    }
    if (missed) note(`FAILED: ${missed} slept on`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
