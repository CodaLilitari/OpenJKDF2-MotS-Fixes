// The first mission with both players: do the two games agree on the level, and on who died? node campaign-fight.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, joinLive, check, shoot } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const alive = m => [...m.values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200));
try {
    await startLobby(web); await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); await joinLive(join, 'JoinTest'); await join.shrink(); await join.quiet();
    await host.waitLog(/has joined the game/, 40000); await sleep(2500);
    await check('just joined', host, join); for (const p of [host, join]) { await p.hook('Invul', 1); }
    const foes = alive(await host.things()); note(`${foes.length} enemies: ` + Object.entries(foes.reduce((o, t) => (o[t.tmpl] = (o[t.tmpl] || 0) + 1, o), {})).map(([k, v]) => `${v} ${k}`).join(', '));
    { const a = foes[0]; await join.hook('GoTo', a.i, 0.6); await sleep(500); await join.shot('aim'); await join.page.keyboard.down('ControlLeft'); await sleep(700); await join.shot('firing'); await host.shot('sees-firing'); await join.page.keyboard.up('ControlLeft'); }
    const t0 = Date.now(); let n = 0;
    while (Date.now() - t0 < 60000 && n + 1 < foes.length) { const [a, b] = [foes[n], foes[n + 1]]; n += 2; if (n === 4) { await sleep(300); } const [x, y] = await Promise.all([shoot(join, a), shoot(host, b)]); note(`joiner shoots ${a.tmpl}#${a.guid}: ${x}; host shoots ${b.tmpl}#${b.guid}: ${y}`); }
    await sleep(3000); const [ha, ja] = [alive(await host.things()), alive(await join.things())]; note(`enemies left: ${ha.length} in the host's game, ${ja.length} in the joiner's`);
    await check('after the fight', host, join); await host.shot('end'); await join.shot('end'); note('host ' + JSON.stringify(await host.state())); note('joiner ' + JSON.stringify(await join.state()));
} catch (e) { note('FAILED', e.stack); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
