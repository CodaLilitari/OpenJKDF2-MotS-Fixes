// The steps every play test shares.
import { sleep, note, MOTS } from './game.mjs';
export async function setUp(p, name) {
    await p.page.evaluate(() => { const e = document.getElementById('save-option'); if (e && e.checked) e.click(); });   // no copy of the files kept in this browser
    await p.pickFolder();
    await p.page.waitForFunction(() => [...document.querySelectorAll('#picker button')].some(e => e.offsetParent && e.id !== "play-saved" && /campaign|^play|^start|join|host|watch/i.test(e.textContent) && e.id !== 'play-saved' && !e.disabled), { timeout: 30000 }); await sleep(400);
    await p.page.evaluate(() => { const f = document.getElementById('fullscreen-option'); if (f && f.checked) f.click(); }); await sleep(100);
    const b = await p.page.evaluateHandle(() => [...document.querySelectorAll('#picker button')].filter(e => e.offsetParent && e.id !== "play-saved" && /campaign|^play|^start|join|host|watch/i.test(e.textContent))[0]); note(`[${p.name}] start button: ` + await b.evaluate(e => e.textContent.trim())); await b.click();
    await p.waitLog(/HD menu pictures/, 60000); await sleep(1800);
    if (name) { await p.type(name); await sleep(250); await p.click(520, 450); await sleep(1200); }
}
export async function hostCampaign(p, name) {
    await p.launch(); await p.open(); await p.page.waitForFunction(() => document.querySelector('[data-a2-coop]')); await sleep(900);
    await (await p.page.$('[data-a2-coop]')).click(); await sleep(500); await setUp(p, name); await sleep(900); await p.shot('hostscreen');
    await p.click(530, 450); await p.waitLog(/players share them|Hosting room/, 30000); await sleep(3500); await p.shot('hosting');
}
export async function joinLive(p, name, title) {
    await p.launch(); await p.open(); await p.page.waitForFunction(() => document.querySelector('[data-a2-join-game]'), { timeout: 15000 }); await sleep(300);
    note(`[${p.name}] row: ` + await p.page.evaluate(() => { const b = document.querySelector('[data-a2-join-game]'); const r = b.closest('li,tr,article,.a2-row,div'); return r.textContent.replace(/\s+/g, ' ').trim().slice(0, 200); }));
    await p.page.evaluate(() => { const b = document.querySelector('[data-a2-join-game]'); b.scrollIntoView({ block: 'center' }); }); await sleep(200); await p.shot('live-now');
    await (await p.page.$('[data-a2-join-game]')).click(); await sleep(500); await setUp(p, name); await sleep(500); await p.shot('joining');
}
// Talk line: T, then the text, then Enter.
export async function talk(p, text) { await p.key('t'); await sleep(350); await p.type(text); await sleep(150); await p.key('Enter'); await sleep(200); }
// A first character: past "No valid characters", a name, Save, and into the game with it.
export async function firstCharacter(p, name) {
    // Mysteries of the Sith asks for more: a name in its own box, and a personality.
    if (MOTS) { await p.click(374, 309); await sleep(1200); await p.click(420, 190); await sleep(500); await p.type(name); await sleep(300); await p.click(548, 449); await sleep(2500); await p.click(555, 440); await sleep(2500); await p.shot('character'); await p.click(575, 440); await sleep(500); return; }
    await p.click(373, 292); await sleep(900); await p.type(name); await sleep(250); await p.click(549, 449); await sleep(900); await p.click(555, 432); await sleep(900); await p.shot('character'); await p.click(575, 432); await sleep(500);
}
// An ordinary game with Experimental Co-op ticked under Advanced, on the campaign's first level.
export async function hostExperimental(p, name) {
    await p.launch(); await p.open(); await p.page.waitForFunction(() => document.querySelector('[data-a2-host]')); await sleep(900);
    await (await p.page.$('[data-a2-host]')).click(); await sleep(700); await setUp(p, name); await sleep(700);
    await p.click(320, 250); await sleep(800); await p.click(460, 100); await sleep(800); await p.click(520, 450); await sleep(1000);
    await p.click(320, 450); await sleep(900); await p.click(80, 290); await sleep(300); await p.click(520, 450); await sleep(900);
    await p.click(400, 183); await sleep(500); await p.shot('hostgame'); await p.click(520, 450); await sleep(1200);
    await firstCharacter(p, name + 'C'); await p.waitLog(/Hosting room/, 20000); await sleep(4000); await p.shot('hosting');
}

// An ordinary match on Jedi Training's nth level (0 is the first), with the rest of the episode to follow.
export async function hostTraining(p, name, nth = 0) {
    await p.launch(); await p.open(); await p.page.waitForFunction(() => document.querySelector('[data-a2-host]')); await sleep(900);
    await (await p.page.$('[data-a2-host]')).click(); await sleep(700); await setUp(p, name); await sleep(700);
    await p.click(320, 250); await sleep(800); await p.click(460, 100); await sleep(800); await p.click(520, 450); await sleep(1000);
    await p.click(27, 313); await sleep(300); await p.click(354, 199); await sleep(600); await p.click(354, 280 + 15 * nth); await sleep(400); await p.shot('hostgame'); await p.click(520, 450); await sleep(1200);
    await firstCharacter(p, name + 'C'); await p.waitLog(/Hosting room/, 20000); await sleep(4000); await p.shot('hosting');
}
// Someone joins an ordinary match, with a first character.
export async function joinMatch(p, name) { await joinLive(p, name); await firstCharacter(p, name + 'C'); }

export const TYPES = { 2: 'actor', 3: 'weapon', 4: 'debris', 5: 'item', 6: 'explosion', 7: 'cog', 8: 'ghost', 9: 'corpse', 10: 'player', 11: 'particle', 12: 'polyline' };
// What two games disagree on, thing by thing (same global id).
// How far apart two things point, in degrees. People, bodies, shots and what lies there to be taken turn all the time.
const turned = (t, u) => [2, 3, 5, 9, 10].includes(t.type) || t.way.length < 6 || u.way.length < 6 ? 0 : Math.max(...[0, 3].map(k => 2 * Math.asin(Math.min(1, Math.hypot(...[0, 1, 2].map(i => t.way[k + i] - u.way[k + i])) / 2)) * 180 / Math.PI));
export function compare(a, b, { far = 0.15, skip = [3, 4, 6, 11, 12] } = {}) {
    const by = m => { const o = new Map(); for (const t of m.values()) if (!skip.includes(t.type)) o.set(t.guid, t); return o; }, A = by(a), B = by(b), out = [];
    const name = t => `${TYPES[t.type] || t.type} ${t.tmpl}#${t.guid}`;
    // A body the host already counts as one can still be a dead enemy for someone who just joined, for some 20 s.
    const kind = t => t.type === 2 && t.flags & 0x200 ? 9 : t.type, health = t => kind(t) === 9 ? 0 : t.hp;
    for (const [g, t] of A) { const u = B.get(g); if (!u) { out.push(`only the first has ${name(t)} at ${t.pos}`); continue; } const d = Math.hypot(...t.pos.map((v, i) => v - u.pos[i])); const w = []; if (kind(t) !== kind(u)) w.push(`type ${TYPES[t.type]} / ${TYPES[u.type]}`); if (t.tmpl !== u.tmpl) w.push(`template ${t.tmpl} / ${u.tmpl}`); if (d > far) w.push(`${d.toFixed(2)} apart`); if (t.stop !== u.stop) w.push(`from stop to stop ${t.stop} / ${u.stop}`); const turn = turned(t, u); if (turn > 4) w.push(`turned ${turn.toFixed(0)} degrees`); for (const k of ['solid', 'drawn', 'model', 'jk', 'on']) if (t[k] !== u[k] && !(k === 'jk' && t.type === 10) && !(k === 'on' && [2, 9, 10].includes(t.type))) w.push(`${k} ${t[k]} / ${u[k]}`); if (Math.abs(t.light - u.light) > 0.05) w.push(`light ${t.light} / ${u.light}`); if ((health(t) > 0) !== (health(u) > 0) || (t.type === 10 && Math.abs(t.hp - u.hp) > 0.5)) w.push(`health ${t.hp} / ${u.hp}`); const f = (t.flags ^ u.flags) & 0x80202; if (f) w.push(`flags differ 0x${f.toString(16)}`); if (w.length) out.push(`${name(t)}: ${w.join(', ')}`); }
    for (const [g, t] of B) if (!A.has(g)) out.push(`only the second has ${name(t)} at ${t.pos}`);
    return { same: [...A.keys()].filter(g => B.has(g)).length, out };
}
export async function check(label, host, join, opts) { const [a, b] = await Promise.all([host.things(), join.things()]); const r = compare(a, b, opts); note(`${label}: ${r.same} things in both games, ${r.out.length} differences${r.out.length ? '\n      ' + r.out.slice(0, 14).join('\n      ') : ''}`); return r; }

// Beside a thing, facing it, and shooting until it dies in that player's own game.
export async function shoot(p, foe, { dist = 0.6, ms = 6000 } = {}) {
    const at = await p.hook('GoTo', foe.i, dist); if (!at) return 'no room beside it'; await sleep(350);
    const t = Date.now(); let dead = false; await p.page.keyboard.down('ControlLeft'); while (Date.now() - t < ms) { await sleep(250); const now = (await p.things()).get(foe.i); dead = !now || now.guid !== foe.guid || now.type !== 2 || now.hp <= 0; if (dead) break; if ((Date.now() - t) % 1500 < 260) await p.hook('GoTo', foe.i, dist); } await p.page.keyboard.up('ControlLeft');
    return dead ? `dead after ${((Date.now() - t) / 1000).toFixed(1)} s` : 'still alive';
}
export const brief = s => `${s.level} gui ${s.gui}${s.multi ? '' : ' (not in a game)'} players ${s.players.map(p => p.name).join('+') || '-'} ready ${s.ready.toString(2)}/${s.conn.toString(2)}${s.released ? ' released' : ''} stages ${s.stage}`;
export async function until(p, what, ok, ms = 30000) { const t = Date.now(); let s; while (Date.now() - t < ms) { s = await p.state(); if (ok(s)) { note(`[${p.name}] ${what} after ${((Date.now() - t) / 1000).toFixed(1)} s: ${brief(s)}`); return s; } await sleep(200); } note(`[${p.name}] NOT ${what} in ${ms / 1000} s: ${brief(s)}`); return null; }
export async function campaign(host, join) {
    await hostCampaign(host, 'HostTest'); await host.shrink(); await joinLive(join, 'JoinTest'); await join.shrink();
    await host.waitLog(/has joined the game/, 40000); await sleep(1200); note('both are in');
}
// From the end of one level into the next: both press through whatever the game shows them.
export async function toLevel(host, join, level, { vote, natural } = {}) {
    const p = [host, join];
    const before = await Promise.all(p.map(x => x.state())), hl = host.log.length, t0 = Date.now(), seen = [new Set(), new Set()], press = [0, 0]; await host.hook('EndLevel', 1);
    // Both are on the score screen: from there the campaign goes on to the level asked for.
    // Some levels go straight into the next one.
    while (true) { const s = await Promise.all(p.map(x => x.state())); if (s.every(x => x.gui === 9)) break; if (natural && s.every((x, k) => x.gui === 5 && x.level && x.level !== before[k].level)) { await host.waitLog(/has joined the game/, 45000, hl); return { ms: Date.now() - t0, seen: ['no screens', 'no screens'], level: s[1].level }; } if (Date.now() - t0 > 20000) throw new Error('the level never ended: ' + s.map(brief).join('; ')); await sleep(150); }
    if (!natural) { const line = await Promise.all(p.map(x => x.hook('Next', level))); if (line[0] < 0 || line[0] !== line[1]) throw new Error('no way to level ' + level + ': ' + line); }
    const names = { 0: 'none', 1: 'score', 2: 'powers', 3: 'vote', 4: 'cutscene', 5: 'ready' }; let entered = [0, 0];
    while (Date.now() - t0 < 45000) {
        const s = await Promise.all(p.map(x => x.state()));
        for (const k of [0, 1]) {
            if (entered[k]) continue;
            if (s[k].gui === 5 && s[k].level && s[k].ms < before[k].ms + (Date.now() - t0) * 0.5 + 2000 && seen[k].size) { entered[k] = Date.now() - t0; continue; }
            if (!s[k].multi) throw new Error(`[${p[k].name}] fell out of the game between levels: ${brief(s[k])}`);
            if (s[k].gui === 5) continue; const st = s[k].stage[k]; seen[k].add(names[st] ?? st);
            if (Date.now() - press[k] < 700) continue; press[k] = Date.now();
            if (st === 1) await p[k].click(565, 440); else if (st === 2) await p[k].click(555, 445); else if (st === 3) await p[k].click(vote === 'dark' ? 170 : 470, 297); else if (st === 5 && !(s[k].ready & (1 << k))) await p[k].click(320, 450);
        }
        if (entered[0] && entered[1]) break; await sleep(150);
    }
    if (!entered[0] || !entered[1]) throw new Error(`never got to level ${level}: host ${brief(await host.state())}; joiner ${brief(await join.state())}`);
    await host.waitLog(/has joined the game/, 45000, hl); await sleep(600); const s = await join.state(); return { ms: Date.now() - t0, seen: seen.map(x => [...x].join('>')), level: s && s.level };
}
// The same comparison three times, some seconds apart: what stays different, and how far apart it is each time.
export async function settle(label, host, join, { times = 3, gap = 5000 } = {}) {
    const seen = new Map(); let last;
    for (let i = 0; i < times; i++) { if (i) await sleep(gap); const [a, b] = await Promise.all([host.things(), join.things()]); last = compare(a, b); for (const l of last.out) { const k = l.split(':')[0].split(' at ')[0], w = l.includes(': ') ? l.slice(l.indexOf(': ') + 2) : 'only one game has it'; (seen.get(k) || seen.set(k, Array(times).fill('-')).get(k))[i] = w; } }
    note(`${label}: ${last.same} things; ${seen.size ? 'differences over ' + (times - 1) * gap / 1000 + ' s:' : 'no differences'}` + [...seen].slice(0, 16).map(([k, v]) => `\n      ${k}: ${v.join(' | ')}`).join('')); return seen;
}
