// An ordinary match with two joiners: how long until each is in, at the first join and when the level changes: node match-join-times.mjs <web> [nth level]
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostTraining, joinMatch, check, brief } from './steps.mjs';
const [web, nth = '0'] = process.argv.slice(2), host = new Player('host', { fresh: true }), a = new Player('joinA', { fresh: true }), b = new Player('joinB', { fresh: true });
const joined = async (from, n, t0, ms = 60000) => { const seen = []; while (seen.length < n && Date.now() - t0 < ms) { const l = host.log.slice(from).filter(x => /has joined the game/.test(x)); while (seen.length < l.length) { seen.push(((Date.now() - t0) / 1000).toFixed(1)); } await sleep(50); } return seen; };
try {
    await startLobby(web); await hostTraining(host, 'HostTest', Number(nth)); await host.shrink(); await host.quiet(); note('hosting ' + brief(await host.state()));
    for (const [p, n] of [[a, 'JoinA'], [b, 'JoinB']]) { const from = host.log.length; let t0 = 0; const going = joinMatch(p, n); while (!(await host.state()).sync[0]) await sleep(20); t0 = Date.now(); const s = await joined(from, 1, t0); note(`${n} was sent the level in ${s[0]} s`); await going; await p.shrink(); await p.quiet(); }
    await sleep(2000); await check('host and JoinA', host, a); await check('host and JoinB', host, b); await host.shot('match'); await b.shot('match');
    const from = host.log.length, at = (await host.state()).level; await host.hook('EndMatch'); let t0 = Date.now(); note('the match on ' + at + ' ends');
    for (const p of [a, b, host]) { { const t = Date.now(); while ((await p.state()).level === at && Date.now() - t < 20000) await sleep(100); } await sleep(500); if (p === host) await host.shot('scores'); await p.click(520, 450); }
    while (true) { const s = await host.state(); if (s.level && s.level !== at && s.gui === 5) break; if (Date.now() - t0 > 40000) throw new Error('no next level: ' + brief(s)); await sleep(50); }
    note('the host is in ' + (await host.state()).level); t0 = Date.now(); const s = await joined(from, 2, t0); note(`after that, the joiners were in after ${s.join(' and ')} s`);
    await sleep(2000); await check('host and JoinA', host, a); await check('host and JoinB', host, b); await b.shot('next');
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); for (const p of [host, a, b]) if (p.page) await p.shot('failed'); }
for (const p of [host, a, b]) if (p.browser) await p.close(); stopLobby(); process.exit(0);
