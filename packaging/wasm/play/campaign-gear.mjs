// What each player carries, level by level: node campaign-gear.mjs <web> n,3,5 [spend]
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel, check } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || 'n').split(',').map(x => x === 'n' ? x : Number(x)), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
const POWERS = { 14: 'mana', 16: 'new stars', 17: 'stars', 19: 'defense', 20: 'rank', 21: 'jump', 22: 'speed', 23: 'seeing', 24: 'pull', 25: 'healing', 26: 'persuasion', 27: 'blinding', 28: 'absorb', 29: 'protection', 30: 'throw', 31: 'grip', 32: 'lightning', 33: 'destruction', 34: 'deadly sight', 35: 'far sight', 36: 'project', 37: 'saber throw', 38: 'push', 39: 'chain lightning' };
const show = async l => { for (const p of [host, join]) { const t = (await p.hook('Inv')).split(' weapon '), m = t[0].split(' ').filter(Boolean).map(x => x.split(':')), f = m.filter(([b]) => POWERS[b]).map(([b, a]) => `${POWERS[b]} ${a}`), w = m.filter(([b, a]) => ((+b >= 121 && +b <= 140) || (+b >= 1 && +b <= 10)) && parseFloat(a) > 0).map(([b]) => b), r = m.filter(([b]) => !POWERS[b] && !((+b >= 121 && +b <= 140) || (+b >= 1 && +b <= 10))).map(x => x.join(':')); note(`${l}, ${p === host ? 'host ' : 'guest'}: ${f.join(', ') || 'no powers'} | weapons ${w.join(' ')} (holds ${t[1]}) | ${r.join(' ')}`); } };
try {
    await startLobby(web); await campaign(host, join); await sleep(2500); await show('level 1');
    for (const n of levels) { const r = await toLevel(host, join, n, { natural: n === 'n' }); await sleep(3000); await show(`level ${n} (${r.level})`); if (process.env.SHOTS) { await host.shot('L' + n); await join.shot('L' + n); } }
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
