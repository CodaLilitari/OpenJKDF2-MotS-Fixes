// An ordinary match with one joiner, on whatever the host screen starts with, and its next level: node match-next-level.mjs <web>
// IDLE=1: nobody clicks anything once the match is over.
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { setUp, firstCharacter, joinMatch, check, brief } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const joined = async (from, t0, ms = 60000) => { while (Date.now() - t0 < ms) { if (host.log.slice(from).some(x => /has joined the game/.test(x))) return ((Date.now() - t0) / 1000).toFixed(1); await sleep(50); } return 'more than ' + ms / 1000; };
try {
    await startLobby(web); await host.launch(); await host.open(); await host.page.waitForFunction(() => document.querySelector('[data-a2-host]')); await sleep(900);
    await (await host.page.$('[data-a2-host]')).click(); await sleep(700); await setUp(host, 'HostTest'); await sleep(700); await host.shot('menu');
    await host.click(320, 250); await sleep(800); await host.shot('multi'); await host.click(460, 100); await sleep(800); await host.shot('protocol'); await host.click(520, 450); await sleep(1000); await host.click(27, 304); await sleep(300); await host.shot('hostgame'); await host.click(520, 450); await sleep(1200);
    await firstCharacter(host, 'HostTestC'); await host.waitLog(/Hosting room/, 20000); await sleep(4000); await host.shot('hosting'); await host.shrink(); await host.quiet(); note('hosting ' + brief(await host.state()));
    { const from = host.log.length, going = joinMatch(join, 'JoinTest'); while (!(await host.state()).sync[0]) await sleep(20); const t0 = Date.now(); note(`the joiner was sent the level in ${await joined(from, t0)} s`); await going; await join.shrink(); await join.quiet(); }
    await sleep(2000); await check('host and joiner', host, join); await host.shot('match'); await join.shot('match');
    const from = host.log.length, at = (await host.state()).level; await host.hook('EndMatch'); let t0 = Date.now(); note('the match on ' + at + ' ends');
    if (process.env.IDLE) { while (Date.now() - t0 < 60000) { const s = await host.state(); if (s.level && s.level !== at && s.gui === 5) break; await sleep(200); } const s = await host.state(); note(`with nobody clicking, ${((Date.now() - t0) / 1000).toFixed(0)} s after the match the host is ${s.gui === 5 ? 'in ' + s.level : 'still on a score screen'}`); await host.shot('idle'); await join.shot('idle'); }
    else for (const p of [join, host]) { { const t = Date.now(); while ((await p.state()).level === at && Date.now() - t < 20000) await sleep(100); } await sleep(500); if (p === host) await host.shot('scores'); await p.click(563, 455); }
    while (true) { const s = await host.state(); if (s.level && s.level !== at && s.gui === 5) break; if (Date.now() - t0 > 60000) throw new Error('no next level: ' + brief(s)); await sleep(50); }
    note('the host is in ' + (await host.state()).level); t0 = Date.now(); note(`after that, the joiner was in after ${await joined(from, t0)} s`);
    await sleep(2000); await check('host and joiner', host, join); await join.shot('next');
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); for (const p of [host, join]) if (p.page) await p.shot('failed'); }
for (const p of [host, join]) if (p.browser) await p.close(); stopLobby(); process.exit(0);
