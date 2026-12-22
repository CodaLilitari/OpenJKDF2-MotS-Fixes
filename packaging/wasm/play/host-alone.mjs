// One browser hosting the campaign alone, level after level: does the tab survive the loading?
//   node host-alone.mjs <web> <levels, e.g. 2-21> <ms between looks at the game while it loads, 0 for none>
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, brief } from './steps.mjs';
const [web, range = '2-21', poll = '150'] = process.argv.slice(2), [a, b] = range.split('-').map(Number), p = new Player('host', { fresh: true }); let n = 0;
try {
    await startLobby(web); await hostCampaign(p, 'Solo'); await p.shrink(); await p.quiet(); await sleep(800); note('engine ' + await p.page.evaluate(() => Module.jkEngine));
    for (let level = a; level <= (b || a); level++) {
        const from = p.log.length; await p.hook('EndLevel', 1); let t9 = Date.now(), up = false;
        while (Date.now() - t9 < 9000 && !p.crashed) { if ((await p.state()).gui === 9) { up = true; break; } await sleep(200); }
        if (!up) { note(`level ${level}: the last one didn't end: ${brief(await p.state())}, entry ${await p.hook('Entry')}`); break; } await sleep(500);
        const line = await p.hook('Next', level); if (line < 0) { note('no level ' + level); break; }
        await p.click(565, 440); await sleep(700); const s1 = await p.state(); if (s1.stage[0] === 2) { await p.click(590, 440); await sleep(700); } if ((await p.state()).stage[0] === 3) { await p.click(470, 297); await sleep(700); }
        await p.click(320, 450); const t = Date.now(); let ok = false;
        while (Date.now() - t < 20000 && !p.crashed) { if (Number(poll)) { await p.state(); await sleep(Number(poll)); } else await sleep(300); if (p.log.slice(from).some(l => /players share them/.test(l))) { ok = true; break; } }
        if (p.crashed) throw new Error('the page crashed'); await sleep(Number(process.env.STAY || 1500)); const s = await p.state(); note(`level ${level}: ${brief(s)}${ok ? '' : ' (?)'}`); n++; const bad = p.log.slice(from).filter(l => /error|assert|abort|fail|exception/i.test(l) && !/404|Premature/.test(l)); if (bad.length) note('    ' + bad.slice(0, 3).map(l => l.trim().slice(0, 160)).join(' | '));
    }
    note(`${n} levels loaded, no crash`);
} catch (e) { note(`AFTER ${n} LEVELS: ${e.message.split('\n')[0]}; page crashed: ${!!p.crashed}`); }
await Promise.race([p.close(), sleep(3000)]); stopLobby(); process.exit(0);
