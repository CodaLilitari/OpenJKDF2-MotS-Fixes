// A joiner leaves an ordinary match and someone new gets their number. Do the other joiner and the new one link directly? node number-reused.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostTraining, joinMatch, check } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), c = new Player('joinC', { fresh: true }); let a = new Player('joinA', { fresh: true }), b = new Player('joinB', { fresh: true });
const link = async (p, id, from, ms) => { const t = Date.now(); try { await p.waitLog(new RegExp(`direct WebRTC link to player ${id} \\(a joiner\\) is up`), ms, from); return `up after ${((Date.now() - t) / 1000).toFixed(1)} s`; } catch (e) { return `still not up after ${ms / 1000} s`; } };
try {
    await startLobby(web); await hostTraining(host, 'HostTest'); await host.shrink(); await host.quiet();
    await Promise.all([joinMatch(a, 'JoinA'), sleep(3000).then(() => joinMatch(b, 'JoinB'))]); { const t = Date.now(); while (host.log.filter(l => /has joined the game/.test(l)).length < 2 && Date.now() - t < 40000) await sleep(200); }
    if (await a.page.evaluate(() => Module.jkNet.myId()) !== 2) [a, b] = [b, a]; for (const p of [a, b]) { await p.shrink(); await p.quiet(); }
    note('players 2 and 3: ' + await link(b, 2, 0, 20000));
    await a.close(); note('player 2 is gone'); await sleep(3000); const from = b.log.length, hf = host.log.length; await joinMatch(c, 'JoinC'); await host.waitLog(/has joined the game/, 40000, hf); note('JoinC is in as player ' + (await c.page.evaluate(() => Module.jkNet.myId())));
    const [x, y] = await Promise.all([link(b, 2, from, 20000), link(c, 3, 0, 20000)]); note(`player 3's link to JoinC: ${x}; JoinC's to player 3: ${y}`);
    await sleep(500); await check('player 3 and JoinC', b, c);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); }
for (const p of [host, a, b, c]) if (p.browser) await p.close(); stopLobby(); process.exit(0);
