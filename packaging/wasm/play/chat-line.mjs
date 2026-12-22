// Does the chat line stay closed after a message with a t in it? node chat-line.mjs <web>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, talk } from './steps.mjs';
const web = process.argv[2], p = new Player('host', { fresh: true });
try {
    await startLobby(web); await hostCampaign(p, 'HostTest'); await p.shrink(); await p.quiet(); await sleep(800);
    for (const [i, s] of ['hi', 'that', 'hello to all', 't', 'late'].entries()) { const from = p.log.length; await talk(p, s); await sleep(900); await p.shot(`x${i}-${s.replace(/ /g, '_')}`); note(JSON.stringify(s) + ': the chat opened ' + p.log.slice(from).filter(l => /Send to all/.test(l)).length + ' time(s)'); await p.key('Escape'); await sleep(300); if (i === 0) { await p.shot('esc'); await p.key('Escape'); await sleep(300); } }
} catch (e) { note('FAILED', e.stack); await p.shot('failed'); }
await p.close(); stopLobby(); process.exit(0);
