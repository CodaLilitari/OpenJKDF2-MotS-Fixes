// Enemies die in a blast that throws them about in the host's game alone. Do they lie at one place in both? node campaign-bodies.mjs <web> <level,level,...>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '1').split(',').map(Number), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const apart = (t, u) => Math.hypot(...t.pos.map((v, i) => v - u.pos[i]));
try {
    await startLobby(web); await campaign(host, join); let bad = 0;
    for (const n of levels) {
        await host.hook('NoEnd', 0); if (n > 1) await toLevel(host, join, n); await sleep(1500); for (const p of [host, join]) await p.hook('Invul', 1); await host.hook('NoEnd', 1);
        const foes = [...(await host.things()).values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200)), was = new Map(foes.map(t => [t.guid, t])), dead = new Set();
        for (const [k, foe] of foes.entries()) { if (dead.size >= 16) break; const a = k * 2.4; if (await host.hook('Throw', foe.i, 3 * Math.cos(a), 3 * Math.sin(a), 1 + k % 3)) dead.add(foe.guid); await sleep(40); }
        await sleep(7000); const [a, b] = (await Promise.all([host.things(), join.things()])).map(m => new Map([...m.values()].map(t => [t.guid, t]))), lines = []; let same = 0, thrown = 0, gone = 0;
        for (const g of dead) { const [t, u] = [a.get(g), b.get(g)]; if (!t && !u) { gone++; continue; } if (!t || !u) { lines.push(`${(t || u).tmpl}#${g}: only in the ${t ? "host's" : "guest's"} game`); continue; } thrown = Math.max(thrown, apart(t, was.get(g))); if (apart(t, u) > 0.05) lines.push(`${t.tmpl}#${g}: ${apart(t, u).toFixed(2)} apart`); else same++; }
        const items = [...a.values()].filter(t => t.type === 5 && t.guid > 0xFFFF), off = items.filter(t => !b.get(t.guid) || apart(t, b.get(t.guid)) > 0.05); for (const t of off) lines.push(`${t.tmpl}#${t.guid}, dropped: ${b.get(t.guid) ? apart(t, b.get(t.guid)).toFixed(2) + ' apart' : 'only in the host\'s game'}`);
        bad += lines.length; note(`level ${n}: ${dead.size} thrown about, up to ${thrown.toFixed(1)} units; ${same} lie at one place in both games${gone ? `, ${gone} are gone from both` : ''}; ${items.length - off.length} of ${items.length} dropped things do`); for (const l of lines.slice(0, 12)) note('      ' + l);
    }
    if (bad) note(`FAILED: ${bad} are somewhere else`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
