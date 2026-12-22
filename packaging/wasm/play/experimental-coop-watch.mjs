// The Experimental Co-op room again, now with a third browser that watches it: node experimental-coop-watch.mjs <web>
import { Player, startLobby, stopLobby, sleep, note, GAME } from './game.mjs'; import { hostExperimental, setUp, talk } from './steps.mjs';
const web = process.argv[2], host = new Player('host', { fresh: true }), eye = new Player('watch', { fresh: true });
try {
    await startLobby(web); await hostExperimental(host, 'HostTest'); await host.shrink(); await host.quiet();
    await eye.launch(); await eye.open(); await eye.page.waitForFunction(() => [...document.querySelectorAll('button')].some(b => b.offsetParent && b.textContent.trim() === 'Watch'), { timeout: 15000 });
    const b = await eye.page.evaluateHandle(() => [...document.querySelectorAll('.a2-btn')].find(b => b.offsetParent && b.textContent.trim() === 'Watch')); await b.click(); await sleep(1500);
    await sleep(1500); const box = () => eye.page.frames().find(f => /-embed/.test(f.url())); if (!box()) throw new Error('no match box');
    await box().waitForFunction(() => { const i = document.getElementById('gamedir'); return i && document.getElementById('picker').open; }, { timeout: 20000 }); await sleep(600);
    await (await box().$('#gamedir')).uploadFile(GAME); note('folder given to the match box'); await sleep(2500); await eye.shot('box-picked');
    note('box: ' + await box().evaluate(() => { const d = document.getElementById('picker'); const b = [...d.querySelectorAll('button')].filter(b => b.offsetParent && b.id !== 'play-saved' && /start|play|watch/i.test(b.textContent)); if (d.open && b[0]) b[0].click(); return 'picker open ' + d.open + ' ' + b.map(x => x.textContent.trim()).join('|'); }));
    await sleep(9000); await eye.shot('watching'); await host.key('w', 900); await talk(host, 'hello to the watcher'); await sleep(2500); await eye.shot('watching2'); await host.shot('host');
    await host.console('thereisnotry'); await sleep(6000); await host.shot('host-after-end'); await eye.shot('watching-after-end');
} catch (e) { note('FAILED', e.stack); await host.shot('failed'); if (eye.page) await eye.shot('failed'); }
await host.close(); if (eye.browser) await eye.close(); stopLobby(); process.exit(0);
