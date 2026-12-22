// The joiner's connection to the lobby and the direct link both go dead with nobody told, as when a router restarts. Do they get back? node connection-dead.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, talk, brief } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
try {
    await startLobby(web, '--hold'); await campaign(host, join); await sleep(2000); await talk(join, 'one'); await sleep(1500); note('before: the host ' + (host.log.some(l => /one/.test(l) && /says/.test(l)) ? 'hears' : 'does not hear') + ' the joiner');
    const hl = host.log.length, jl = join.log.length, t = Date.now();
    await join.page.evaluate(() => { const n = Module.jkNet, dead = c => { if (c) { c.send = () => {}; c.onmessage = null; } }, p = n.peers[1]; dead(n.ws); if (p) { dead(p.dc); dead(p.pos); dead(p.mc); setTimeout(() => { if (n.peers[1] === p) n.hostLinkDown(p, 'test'); }, 6000); } }); note('the joiner is cut off');
    let k = 0, heard = 0; while (Date.now() - t < 45000 && !heard) { k++; await talk(join, 'try' + 'abcdefghijklmnopqrstuvwxyz'[k % 26]); await sleep(1200); if (host.log.slice(hl).some(l => /says 'try/.test(l))) heard = Date.now() - t; const s = await join.state(); if (!s.multi) { note('the joiner fell out of the game'); break; } }
    note(heard ? `the host hears the joiner again after ${(heard / 1000).toFixed(0)} s` : `the host heard nothing for ${((Date.now() - t) / 1000).toFixed(0)} s`);
    await sleep(6000); note('host: ' + brief(await host.state())); note('joiner: ' + brief(await join.state()));
    for (const [p, i] of [[host, hl], [join, jl]]) for (const l of p.log.slice(i).filter(l => /relay|lobby|direct|link|left|dropping|seat|connection/i.test(l)).slice(0, 9)) note(`   [${p.name}] ${l.trim().slice(0, 170)}`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); }
for (const p of [host, join]) if (p.browser) await p.close(); stopLobby(); process.exit(0);
