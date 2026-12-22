// The host has been everywhere in a level (used every switch and door, shot every breakable wall, set off every trigger) when someone joins.
// Does the joiner see the level as it is by now? node campaign-late-join.mjs <web> <level,level,...>
//   WITH=1: the joiner is there from the start instead, to compare with.
import { Player, startLobby, stopLobby, sleep, note } from './game.mjs'; import { hostCampaign, joinLive, compare, brief } from './steps.mjs';
const web = process.argv[2], levels = (process.argv[3] || '1').split(',').map(Number), host = new Player('host', { fresh: true }); let join;
const fields = s => Object.fromEntries(s.split(' ').map(x => [x.slice(0, x.indexOf('=')), x.slice(x.indexOf('=') + 1)]));
// The host alone, on to another level of the campaign.
const alone = async n => {
    const was = (await host.state()).level; await host.hook('NoEnd', 0); await host.hook('EndLevel', 1); let t = Date.now(), press = 0, next = false;
    while (Date.now() - t < 60000) {
        const s = await host.state(), st = s.stage[0]; if (s.gui === 5 && s.level && s.level !== was) { await sleep(2500); return s.level; }
        if (s.gui === 9) { if (!next) { if (await host.hook('Next', n) < 0) throw new Error('no way to level ' + n); next = true; } if (Date.now() - press > 700) { press = Date.now(); if (st === 1) await host.click(565, 440); else if (st === 2) await host.click(555, 445); else if (st === 3) await host.click(470, 297); else if (st === 5 && !(s.ready & 1)) await host.click(320, 450); } }
        await sleep(120);
    }
    throw new Error('never got to level ' + n + ': ' + brief(await host.state()));
};
const come = async () => { const from = host.log.length; join = new Player('join', { fresh: true }); await joinLive(join, 'JoinTest'); await join.shrink(); await join.quiet(); await host.waitLog(/has joined the game/, 45000, from); };
const everywhere = async () => { await host.hook('NoEnd', 1); await host.hook('Invul', 1); await host.hook('Keys'); for (let i = 0; ; i += 500) { const left = await host.hook('TryAll', i, 500); await sleep(60); if (left <= 0) break; } };
const parts = async kind => {
    const [a, b] = (await Promise.all([host, join].map(p => p.hook('World', kind)))).map(s => s.match(/.{8}/g) || []), out = []; for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) out.push(i);
    const groups = new Map(); for (const i of out.slice(0, 400)) { const [x, y] = (await Promise.all([host, join].map(p => p.hook('Part', kind, i)))).map(fields), d = Object.keys(x).filter(k => x[k] !== y[k] && !(k === 'flags' && ((parseInt(x[k], 16) ^ parseInt(y[k], 16)) & ~0x8000) === 0)); if (!d.length) continue; const k = d.join('+'); (groups.get(k) || groups.set(k, []).get(k)).push(`${kind ? 'sector' : 'surface'} ${i}${x.sector ? ' (sector ' + x.sector + ')' : ''}: ` + d.map(f => `${f} ${x[f]} / ${y[f]}`).join(', ')); }
    return { all: a.length, out: out.length, groups };
};
try {
    await startLobby(web); await hostCampaign(host, 'HostTest'); await host.shrink(); await host.quiet(); await sleep(1500);
    for (const n of levels) {
        const level = n === 1 ? (await host.state()).level : await alone(n);
        if (process.env.WITH) await come(); await everywhere(); await sleep(Number(process.env.WAIT || 9000)); if (!process.env.WITH) await come(); await sleep(3500);
        const [a, b] = await Promise.all([host.things(), join.things()]), t = compare(a, b), s = await parts(0), c = await parts(1);
        note(`level ${n} (${level}): ${t.same} things, ${t.out.length} differ; ${s.all} surfaces, ${[...s.groups.values()].reduce((x, y) => x + y.length, 0)} differ; ${c.all} sectors, ${[...c.groups.values()].reduce((x, y) => x + y.length, 0)} differ`);
        for (const l of t.out.slice(0, 12)) note('      ' + l); for (const g of [s.groups, c.groups]) for (const [k, l] of g) note(`      ${l.length} by ${k}: ` + l.slice(0, 4).join(' | '));
        { const [x, y] = (await Promise.all([host, join].map(p => p.hook('Anims')))).map(s => { const m = new Map(); for (const l of s.split('\n').filter(Boolean)) { const k = l.replace(/ by .*/, ''); m.set(k, (m.get(k) || 0) + 1); } return m; }), d = [...new Set([...x.keys(), ...y.keys()])].filter(k => (x.get(k) || 0) !== (y.get(k) || 0));
          note(`      moving walls and skies: ${[...x.values()].reduce((a, b) => a + b, 0)} on the host, ${[...y.values()].reduce((a, b) => a + b, 0)} here${d.length ? ': ' + d.slice(0, 6).map(k => `${k} ${x.get(k) || 0} / ${y.get(k) || 0}`).join(' | ') : ''}`); }
        await join.close(); await sleep(1500);
    }
} catch (e) { note('FAILED', e.stack.split('\n').slice(0, 3).join(' ')); await host.shot('failed'); if (join?.page) await join.shot('failed'); }
await host.close(); stopLobby(); process.exit(0);
