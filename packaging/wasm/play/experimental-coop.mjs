// An Experimental Co-op room: hosted, listed, joined, played, and what the lobby says of it: node experimental-coop.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostExperimental, joinLive, firstCharacter, talk } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const both = async l => { await host.shot(l); await join.shot(l); };
try {
    await startLobby(web); await hostExperimental(host, 'HostTest'); await host.shrink(); await host.quiet();
    await joinLive(join, 'JoinTest'); await sleep(1500); await join.shot('after-join'); await firstCharacter(join, 'JoinChar'); await sleep(1500); await join.shot('after-char'); await join.shrink(); await join.quiet();
    await host.waitLog(/has joined/, 40000); note('joined: ' + host.log.find(l => /has joined/.test(l))); await sleep(1500);
    await talk(join, 'hello'); await join.key('w', 600); await sleep(600); await both('in');
} catch (e) { note('FAILED', e.stack); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
