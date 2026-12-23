// The scene that a level begins with, such as before a boss: do both see it, and for as long? node campaign-scene.mjs <web> <level,level,...>
// Jedi Knight's are 7, 11, 14, 16, 20 and 21. After 14 comes the vote, so put that last. SECS_SCENE: how long to look (24)
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { campaign, toLevel } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '7').split(',').map(Number), secs = Number(process.env.SECS_SCENE || 24), host = new Player('host', { fresh: true }), join = new Player('join', { fresh: true });
try {
    await startLobby(web); await campaign(host, join); let bad = 0;
    for (const n of levels) {
        const looks = [], from = Date.now(); let on = false; const going = toLevel(host, join, n).then(r => { on = true; return r; }); let shot = 0, level = '';
        while (Date.now() - from < 45000) {
            const s = await Promise.all([host.state(), join.state()]).catch(() => null); if (!s) { await sleep(200); continue; }
            if (on || s.every(x => x.gui === 5 && x.scene)) looks.push([Date.now(), s[0].scene && s[0].gui === 5, s[1].scene && s[1].gui === 5]); if (on) level = s[1].level;
            if (shot < 2 && looks.length && Date.now() - looks[0][0] > 3000 * (shot + 1)) { shot++; await Promise.all([host.shot(`L${n}`), join.shot(`L${n}`)]); }
            if (on && looks.length && Date.now() - looks[0][0] > secs * 1000) break; await sleep(200);
        }
        await going; const lasted = k => { const seen = looks.filter(l => l[k]); return seen.length ? (seen[seen.length - 1][0] - looks[0][0]) / 1000 : 0; }, [h, j] = [lasted(1), lasted(2)]; if (Math.abs(h - j) > 3 || Math.min(h, j) < 3) bad++;
        note(`level ${n} (${level}): the camera was on a scene for ${h.toFixed(1)} s in the host's game and ${j.toFixed(1)} s in the guest's`);
    }
    if (bad) note(`FAILED: ${bad} not seen by both`);
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join.page) await join.shot('failed'); }
await host.close(); if (join.browser) await join.close(); stopLobby(); process.exit(0);
