// The light-or-dark vote after the Maw: node campaign-vote.mjs <web> <host's vote> <joiner's vote>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel, check, brief, until } from './steps.mjs';
const [web, hv = 'light', jv = 'light'] = process.argv.slice(2), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true }), at = { light: 470, dark: 170 }, both = async l => { await host.shot(l); await join.shot(l); };
try {
    await startLobby(web); await campaign(host, join); const r = await toLevel(host, join, 14); note('at ' + r.level); await sleep(1500);
    await host.hook('EndLevel', 1); await Promise.all([until(host, 'at the vote', s => s.gui === 11, 12000), until(join, 'at the vote', s => s.gui === 11, 12000)]); await sleep(900); await both('v1');
    await join.click(at[jv], 297); await sleep(1500); await both('v2-joiner-voted'); await host.click(at[hv], 297); await sleep(2500); await both('v3-both-voted'); note('host: ' + brief(await host.state()) + '; joiner: ' + brief(await join.state()));
    const hl = host.log.length, p = [host, join], t = Date.now(), done = [false, false];
    while (Date.now() - t < 30000 && !(done[0] && done[1])) for (const k of [0, 1]) { const s = await p[k].state(); if (s.gui === 5) { done[k] = true; continue; } if (s.gui !== 9) { await sleep(150); continue; } const st = s.stage[k]; if (st === 1) await p[k].click(565, 440); else if (st === 2) await p[k].click(590, 440); else if (!(s.ready & (1 << k))) await p[k].click(320, 450); await sleep(500); }
    await host.waitLog(/has joined the game/, 40000, hl); await sleep(1500); const [a, b] = await Promise.all(p.map(x => x.state())); note(`host voted ${hv}, joiner ${jv}: host is in ${a.level}, joiner in ${b.level}`); await check('there', host, join); await both('v4');
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 2).join(' ')); await both('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
