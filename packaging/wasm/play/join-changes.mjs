// What changes in the level while someone joining is still being sent it: node join-changes.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, joinLive, check } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const alive = m => [...m.values()].filter(t => t.type === 2 && t.hp > 0 && !(t.flags & 0x80200));
try {
    await startLobby(web); await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); await host.hook('Invul', 1); await sleep(300);
    const joining = joinLive(join, 'JoinTest').then(() => join.shrink()).then(() => join.quiet());
    let s, t0 = 0; const t = Date.now();
    while (true) { s = await host.state(); if (s.sync[0] && !t0) { t0 = Date.now(); note('the host starts sending the level'); } if (s.sync[0] && s.sync[1] === 3 && s.sync[2] > 0.45 * s.sync[4]) break; if (Date.now() - t > 60000 || (t0 && !s.sync[0])) throw new Error('missed it: ' + JSON.stringify(s.sync)); await sleep(20); }
    const at = s.sync[2], before = await host.things();
    const foes = alive(before).filter(x => x.i < at).slice(0, 8), items = [...before.values()].filter(x => x.type === 5 && x.i < at && !(x.flags & 0x80200)).slice(0, 5);
    for (const f of foes) await host.hook('Hurt', f.i, 1000, 1);
    for (const x of items) { await host.hook('GoTo', x.i, 0.02); await sleep(120); }
    s = await host.state(); note(`with ${at} of ${s.sync[4]} things sent, the host killed ${foes.length} enemies and walked over ${items.length} items (now at ${s.sync[0] ? s.sync[2] : 'the end'})`);
    await joining; await host.waitLog(/has joined the game/, 40000); while ((await host.state()).sync[0]) await sleep(20); note(`the join took ${((Date.now() - t0) / 1000).toFixed(1)} s or a little less`);
    await sleep(2500); await check('after the join', host, join); const [h, j] = [await host.things(), await join.things()];
    const by = (m, g) => [...m.values()].find(x => x.guid === g), look = x => !x ? 'gone' : x.flags & 0x80000 ? 'taken' : x.type === 2 ? (x.hp > 0 && !(x.flags & 0x200) ? 'alive' : 'dead') : x.type === 9 ? 'dead' : 'there';
    for (const x of [...foes, ...items]) note(`   ${x.tmpl}#${x.guid}: ${look(by(h, x.guid))} for the host, ${look(by(j, x.guid))} for the joiner`);
    if (process.env.LATER) { await sleep(Number(process.env.LATER) * 1000); await check(`${process.env.LATER} s later`, host, join); }
    await host.shot('after'); await join.shot('after');
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
