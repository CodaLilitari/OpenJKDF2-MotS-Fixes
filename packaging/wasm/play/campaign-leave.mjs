// Between two levels of either game's campaign, and after its last one: node campaign-leave.mjs <web> quit | tab | host | before | end | again [last level]
//   end: from the last level to the main menu; again: and from there the host starts the campaign once more, and the joiner joins it from the game's own list
//   before: the joiner closes the tab, and the level ends 0 to 10 s later (six levels, one each)
//   quit: the joiner quits on the ready screen; tab: the joiner closes the tab on the score screen; host: the host quits on the ready screen
import { Player, startLobby, stopLobby, sleep, note, MOTS } from './game.mjs'; import { campaign, toLevel, brief, check, joinLive } from './steps.mjs';
const web = process.argv[2], how = process.argv[3] || 'quit', last = Number(process.argv[4] || (MOTS ? 13 : 21)), host = new Player('host', { fresh: true }); let join = new Player('join', { fresh: true });
const both = async l => { await host.shot(l); if (!join.gone) await join.shot(l); }, READY = 5;
// Presses one player through the screens after a level, as far as the stage asked for.
const walk = async (p, k, to) => { const t = Date.now(); while (Date.now() - t < 30000) { const s = await p.state(), st = s.gui === 9 ? s.stage[k] : 0; if (st >= to) return note(`[${p.name}] at stage ${st}`); if (st === 1) await p.click(565, 440); else if (st === 2) await p.click(555, 445); else if (st === 3) await p.click(470, 297); await sleep(st ? 600 : 150); } throw new Error(`[${p.name}] never got to stage ${to}: ` + brief(await p.state())); };
// Writes down every change in what a player is shown, with a picture of each.
const follow = async (p, k, ms, press) => { let was = '', t = Date.now(), at = 0; while (Date.now() - t < ms && !p.gone) { let s; try { s = await p.state(); } catch (e) { note(`[${p.name}] ` + e.message.slice(0, 90)); return; } const now = `gui ${s.gui}${s.multi ? '' : ', not in a game'}, stage ${s.stage[k]}, ${s.level}`; if (now !== was) { was = now; note(`[${p.name}] ${((Date.now() - t) / 1000).toFixed(1)} s: ${now}`); await sleep(250); await p.shot(`end-${s.gui}-${s.stage[k]}`); } if (press && Date.now() - at > 1500) { at = Date.now(); if (s.gui === 9) { const st = s.stage[k]; if (st === 1) await p.click(565, 440); else if (st === 2) await p.click(555, 445); else if (st === 3) await p.click(470, 297); else if (st === 5 && !(s.ready & (1 << k))) await p.click(320, 450); } } await sleep(120); } };
const inv = async p => (await p.hook('Inv'));
try {
    await startLobby(web); await campaign(host, join); if (how === 'again') { await sleep(1500); note('the first time, the host carries: ' + await inv(host)); note('the first time, the joiner carries: ' + await inv(join)); } const from = host.log.length, jfrom = join.log.length;
    if (how === 'end' || how === 'again') {
        const r = await toLevel(host, join, last); note(`level ${last} (${r.level}) by way of ${r.seen.join(' / ')}`); await sleep(1500);
        await host.hook('EndLevel', 1); await Promise.all([follow(host, 0, 9000, true), follow(join, 1, 9000, true)]);
        for (const p of [host, join]) note(`${p.name}: ` + brief(await p.state()));
        note('--- Escape on the credits, first the joiner, then the host'); for (const [p, k] of [[join, 1], [host, 0]]) { await p.key('Escape', 90); await follow(p, k, 4000); }
        await sleep(1500); await both('menu'); for (const p of [host, join]) note(`${p.name}: ` + brief(await p.state()));
        if (how === 'again') {
            const hl = host.log.length, multi = async p => { await p.click(320, MOTS ? 245 : 220); await sleep(900); };
            await multi(host); await host.shot('multi'); await host.click(320, 190); await sleep(900); await host.shot('hostagain'); await host.click(530, 450);
            await host.waitLog(/players share them|Hosting room/, 30000, hl); await sleep(5000); await host.shot('again'); note('host: ' + brief(await host.state())); note('once more, the host carries: ' + await inv(host));
            const from = host.log.length; await multi(join); await join.click(180, 100); await sleep(900); await join.click(520, 450); await sleep(3000); await join.shot('list'); await join.click(272, 171); await sleep(500); await join.shot('picked'); await join.click(520, 450);
            await host.waitLog(/has joined the game/, 40000, from).catch(e => note(e.message)); await sleep(2500); await join.shot('again'); note('joiner: ' + brief(await join.state())); note('once more, the joiner carries: ' + await inv(join)); await check('once more', host, join);
        }
    } else if (how === 'before') {
        for (const [i, wait] of [0, 1000, 3000, 5000, 7000, 10000].entries()) {
            const was = (await host.state()).level; await join.browser.close(); await sleep(wait); await host.hook('EndLevel', 1); const t = Date.now(); let s, press = 0, seen = 0;
            while (Date.now() - t < 30000) { s = await host.state(); if (s.gui === 5 && s.level && s.level !== was) break; if (s.gui === 9) { seen = Math.max(seen, s.conn); if (Date.now() - press > 700) { press = Date.now(); const st = s.stage[0]; if (st === 1) await host.click(565, 440); else if (st === 2) await host.click(555, 445); else if (st === 3) await host.click(470, 297); else if (st === 5 && !(s.ready & 1)) await host.click(320, 450); } } await sleep(60); }
            note(`the joiner's tab closes, ${was} ends ${wait / 1000} s later: the host is ${s.gui === 5 ? `in ${s.level} after ${((Date.now() - t) / 1000).toFixed(1)} s` : 'STUCK: ' + brief(s)}${seen & 2 ? ' (waited for the joiner at first)' : ''}`);
            if (s.gui !== 5) break; if (i === 5) break; join = new Player('join', { fresh: true }); const from = host.log.length; await sleep(2500); await joinLive(join, 'JoinTest'); await join.shrink(); await host.waitLog(/has joined the game/, 45000, from); await sleep(1500);
        }
        join.gone = true;
    } else {
        await host.hook('EndLevel', 1);
        if (how === 'tab') { await walk(host, 0, 2); await sleep(500); note('--- the joiner closes the tab on the score screen'); join.gone = true; await join.browser.close(); }
        else { await Promise.all([walk(host, 0, READY), walk(join, 1, READY)]); await sleep(800); await both('ready'); const p = how === 'quit' ? join : host; note(`--- the ${how === 'quit' ? 'joiner' : 'host'} quits on the ready screen`); await p.click(100, 450); await sleep(900); await p.shot('asked'); await p.click(424, 309); }
        await sleep(3500); await both('after'); for (const p of join.gone ? [host] : [host, join]) note(`${p.name}: ` + brief(await p.state()));
        if (how === 'host') { await sleep(6000); await both('later'); note('joiner: ' + brief(await join.state())); note('the joiner heard: ' + (join.log.slice(jfrom).filter(l => /left|quit|disconnect|gone|lost|host/i.test(l)).slice(-4).join(' | ') || 'nothing')); }
        else { await follow(host, 0, 12000, true); const s = await host.state(); note(`the host is ${s.gui === 5 ? 'in ' + s.level : 'NOT in the next level'}: ` + brief(s)); await host.shot('next'); note('the host heard: ' + (host.log.slice(from).filter(l => /left|quit|disconnect|gone|lost/i.test(l)).slice(-4).join(' | ') || 'nothing')); }
    }
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await both('failed'); }
await host.close(); if (join.browser && !join.gone) await join.close(); stopLobby(); process.exit(0);
