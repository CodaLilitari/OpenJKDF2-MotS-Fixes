// Both players go at a level's enemies with the saber, which level 11 gives them: node campaign-saber.mjs <web> <level> [weapon key]
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel, compare } from './steps.mjs';
const [web, level = '5', key = '0'] = process.argv.slice(2), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
try {
    await startLobby(web); await campaign(host, join); await toLevel(host, join, 11); await toLevel(host, join, Number(level)); await sleep(1500);
    for (const p of [host, join]) { await p.hook('Invul', 1); await p.key(key); } await sleep(1800); for (const p of [host, join]) note(`[${p.name}] weapon ` + (await p.hook('Inv')).split(' weapon ')[1]);
    const foes = [...(await host.things()).values()].filter(t => t.type === 2 && t.hp > 0 && !/droid|cam|ped|woman|man\d|bot/i.test(t.tmpl)), tally = { host: [0, 0, 0], join: [0, 0, 0] }; note(`${foes.length} enemies`);
    const strike = async (p, foe) => {
        const t = tally[p.name], t0 = Date.now(); let dead = false; if (!await p.hook('GoTo', foe.i, 0.25)) return; t[0]++;
        while (!dead && Date.now() - t0 < 4500) { await p.page.keyboard.down('ControlLeft'); await sleep(350); await p.page.keyboard.up('ControlLeft'); await sleep(150); const now = (await host.things()).get(foe.i); dead = !now || now.guid !== foe.guid || now.type !== 2 || now.hp <= 0; if (!dead && (Date.now() - t0) % 1400 < 520) await p.hook('GoTo', foe.i, 0.25); }
        if (dead) { t[1]++; t[2] += Date.now() - t0; } note(`  ${p.name} strikes ${foe.tmpl}#${foe.guid} (${foe.hp}): ${dead ? 'dead after ' + ((Date.now() - t0) / 1000).toFixed(1) + ' s' : 'still alive'}`);
    };
    for (let i = 0; i + 1 < foes.length && i < 14; i += 2) await Promise.all([strike(join, foes[i]), strike(host, foes[i + 1])]);
    await sleep(1500); note('struck, killed, ms: ' + JSON.stringify(tally)); const r = compare(await host.things(), await join.things()); note(`${r.same} things in both games, ${r.out.length} differ${r.out.length ? ': ' + r.out.slice(0, 8).join(' | ') : ''}`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
