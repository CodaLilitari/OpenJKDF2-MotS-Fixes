// The host has found some of a level's secrets when someone joins: what does the score say then, for both? node campaign-secrets.mjs <web> [how many]
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, joinLive, toLevel } from './steps.mjs';
const web = process.argv[2], n = Number(process.argv[3] ?? 2), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const secrets = async p => { const m = (await p.hook('Inv')).split(' ').map(x => x.split(':')), of = b => parseFloat((m.find(([k]) => k === String(b)) || [0, 0])[1]); return `${of(70)} of ${of(71)}`; };
const show = async l => note(`${l}: the host's game says ${await secrets(host)}${join.page ? `, the joiner's ${await secrets(join)}` : ''}`);
try {
    await startLobby(web); await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); await show('the host alone');
    for (let i = 0; i < n; i++) await host.hook('Secret', i); await sleep(600); await show(`the host finds ${n} secrets`);
    await joinLive(join, 'JoinTest'); await join.shrink(); await join.quiet(); await host.waitLog(/has joined the game/, 40000); await sleep(2500); await show('someone joins');
    await host.hook('Secret', n); await sleep(1200); await show('the host finds another');
    await join.hook('Secret', n + 1); await sleep(1500); await show('the joiner finds one');
    await host.quiet(false); await host.hook('EndLevel', 1); await sleep(2500); await host.shot('score'); await join.quiet(false); await sleep(400); await join.shot('score');
    const r = await toLevel(host, join, 2).catch(e => note(e.message)); await sleep(2500); if (r) await show('on ' + r.level);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
