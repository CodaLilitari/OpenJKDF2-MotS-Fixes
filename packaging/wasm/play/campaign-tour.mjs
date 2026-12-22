// The campaign, level by level, with both players: node campaign-tour.mjs <web> 2,3,4 [light|dark]
// n in place of a number: whatever the campaign itself has next, with its cutscene.
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel, check, compare, settle } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '2,3').split(',').map(x => x === 'n' ? x : Number(x)), vote = process.argv[4] || 'light', host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
try {
    await startLobby(web); await campaign(host, join); await check('level 1', host, join);
    for (const n of levels) {
        const hl = host.log.length, jl = join.log.length, r = await toLevel(host, join, n, { vote, natural: n === 'n' }); await sleep(2500); const c = await (process.env.SETTLE ? settle : check)(`level ${n} (${r.level}), ${(r.ms / 1000).toFixed(0)} s after the last one ended, by way of ${r.seen.join(' / ')}`, host, join);
        await join.key('w', 400); await sleep(400); if (process.env.SHOTS !== '0') { await host.shot('L' + n); await join.shot('L' + n); }
        for (const [p, k] of [[host, hl], [join, jl]]) { const bad = p.log.slice(k).filter(l => /error|assert|abort|crash|fail|RESTORE|unreach|exception/i.test(l) && !/404|Premature/.test(l)); if (bad.length) note(`   [${p.name}] ${bad.length} complaints: ` + bad.slice(0, 4).map(l => l.trim().slice(0, 150)).join(' | ')); }
    }
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
