// The guest goes ahead alone: do the enemies there wake up, and go for them? node campaign-alone.mjs <web> <level,level,...>
//   EACH: how many enemies they visit in each level (8)
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '1').split(',').map(Number), each = Number(process.env.EACH || 8), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
try {
    await startLobby(web); await campaign(host, join); let missed = 0;
    for (const n of levels) {
        if (n > 1) await toLevel(host, join, n); await sleep(1500); for (const p of [host, join]) await p.hook('Invul', 1);
        const s = await host.state(), me = s.players.find(p => p.name === 'JoinTest'), at = s.players.find(p => p.name === 'HostTest').pos, minds = await host.minds(), far = t => Math.hypot(...t.pos.map((v, i) => v - at[i]));
        const guid = [...(await host.things()).values()].find(t => t.i === me.idx).guid, foes = [...(await join.things()).values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200) && minds.get(t.guid)?.awake === 0).sort((a, b) => far(b) - far(a)), tally = { asleep: foes.length, seen: 0, woke: 0, after: 0 }, lines = [];
        for (const foe of foes) {
            if (tally.seen >= each) break;
            if ((await host.minds()).get(foe.guid)?.awake !== 0) continue;      // somebody else's noise
            if (!await join.hook('GoTo', foe.i, 1)) continue; let woke = 0, after = 0, seen = 0;
            for (let i = 0; i < 20 && !after; i++) { await sleep(200); seen ||= (await join.things()).get(foe.i)?.flags & 0x100000; const m = (await host.minds()).get(foe.guid); if (!m) break; woke ||= m.awake; after = m.target === guid; if (woke && i > 12) break; }
            if (!seen) continue; tally.seen++; tally.woke += !!woke; tally.after += !!after; lines.push(`${foe.tmpl}#${foe.guid}, ${far(foe).toFixed(0)} from the host: ${woke ? 'wakes' : 'SLEEPS ON'}${after ? ' and goes for the guest' : ''}`);
        }
        missed += tally.seen - tally.woke; note(`level ${n} (${s.level}): ${tally.asleep} asleep, the guest saw ${tally.seen}: ${tally.woke} woke, ${tally.after} went for them`); for (const l of lines) note('      ' + l); if (process.env.SHOTS) { await join.shot('L' + n); }
    }
    if (missed) note(`FAILED: ${missed} slept on`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
