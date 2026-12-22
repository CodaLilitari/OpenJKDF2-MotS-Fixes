// Plays a web build of the game in real browsers against lobby.mjs.
// Every file stays on this computer: the page reads the game folder itself.
import puppeteer from 'puppeteer-core'; import { spawn } from 'node:child_process'; import { mkdirSync, appendFileSync, writeFileSync, rmSync, readdirSync } from 'node:fs'; import { join } from 'node:path'; import { tmpdir } from 'node:os';
const need = (name, what) => { if (!process.env[name]) { console.error(`Set ${name} to ${what}.`); process.exit(2); } return process.env[name]; };
export const CHROME = need('CHROME', 'the program chrome-headless-shell'), GAME = need('GAME', "the folder of an installed Jedi Knight or Mysteries of the Sith");
// What the browsers keep, their own copy of the game's files included, and what the tests write down.
export const WORK = process.env.WORK || join(tmpdir(), 'jkweb-play'), OUT = join(WORK, 'out'); mkdirSync(OUT, { recursive: true });
const episodes = readdirSync(GAME).find(f => f.toLowerCase() === 'episode'); export const MOTS = !!episodes && readdirSync(join(GAME, episodes)).some(f => /^jkm.*\.goo$/i.test(f));
export const sleep = ms => new Promise(r => setTimeout(r, ms));
const T0 = Date.now(); export const now = () => ((Date.now() - T0) / 1000).toFixed(1).padStart(6);
export const note = (...a) => { const s = `${now()} ${a.join(' ')}`; console.log(s); };
let port = 8080, lobbyProc, shared;
export function startLobby(web, ...opts) {
    port = 8000 + Math.floor(Math.random() * 900);
    return new Promise((ok, no) => {
        lobbyProc = spawn(process.execPath, [new URL('lobby.mjs', import.meta.url).pathname, web, String(port), ...opts, ...(process.env.LOBBY ? process.env.LOBBY.split(' ') : [])], { stdio: ['ignore', 'pipe', 'inherit'] });
        let first = true; lobbyProc.stdout.on('data', d => { for (const l of d.toString().trim().split('\n')) { console.log(`${now()} [lobby] ${l.trim()}`); } if (first) { first = false; ok(port); } });
        lobbyProc.on('exit', c => first && no(new Error('lobby exit ' + c)));
    });
}
export const stopLobby = () => lobbyProc && lobbyProc.kill();
export class Player {
    constructor(name, { w = 800, h = 600, fresh = false, noisy = false } = {}) { Object.assign(this, { name, w, h, noisy, log: [] }); this.dir = join(WORK, 'profiles', name); if (fresh) rmSync(this.dir, { recursive: true, force: true }); mkdirSync(this.dir, { recursive: true }); this.file = join(OUT, name + '.log'); writeFileSync(this.file, ''); this.n = 0; }
    // SHARED=1: one Chrome for everybody, each in a window of their own that shares nothing with the others. Takes some 300 MB less.
    async launch() {
        if (process.env.SHARED && shared) { const c = await shared.createBrowserContext(); this.browser = { close: () => c.close(), process: () => null }; this.page = await c.newPage(); }
        else this.browser = await puppeteer.launch({ executablePath: CHROME, headless: 'shell', dumpio: false, userDataDir: this.dir, protocolTimeout: 120000, defaultViewport: { width: this.w, height: this.h }, args: ['--no-sandbox', '--disable-breakpad', '--disable-crash-reporter', '--enable-logging=stderr', '--v=0', ...(process.env.FLAGS ? process.env.FLAGS.split(' ') : []), '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--disable-features=WebRtcHideLocalIpsWithMdns', '--allow-loopback-in-peer-connection', '--autoplay-policy=no-user-gesture-required', '--mute-audio', '--disable-dev-shm-usage', '--no-proxy-server', '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows'] });
        if (!this.page) { const f = join(OUT, this.name + '.chrome'); writeFileSync(f, ''); for (const io of [this.browser.process().stderr, this.browser.process().stdout]) if (io) io.on('data', d => appendFileSync(f, d)); }
        if (!this.page) { this.page = (await this.browser.pages())[0]; if (process.env.SHARED) shared = this.browser; }
        // No graphics card here: the picture is only drawn while a screenshot
        // is taken, so the game itself runs at full speed the rest of the time.
        await this.page.evaluateOnNewDocument(() => { window.__draw = true; const P = WebGL2RenderingContext.prototype; for (const f of ['drawElements', 'drawArrays', 'drawElementsInstanced', 'drawArraysInstanced', 'clear', 'blitFramebuffer']) { const o = P[f]; P[f] = function() { if (window.__draw) return o.apply(this, arguments); }; } });
        // NORTC=1: no direct links, everything through the lobby.
        if (process.env.NORTC) await this.page.evaluateOnNewDocument(() => { window.RTCPeerConnection = window.webkitRTCPeerConnection = undefined; });
        this.page.on('console', m => this.say(m.type() === 'log' ? '' : m.type() + ': ', m.text())); this.page.on('pageerror', e => this.say('PAGE ERROR ', String(e))); this.page.on('error', e => { this.crashed = true; this.say('CRASH ', String(e)); });
        this.page.on('dialog', d => { this.say('DIALOG ', d.message()); d.accept().catch(() => {}); });
        return this;
    }
    say(kind, text) { const s = `${now()} ${kind}${text}`; this.log.push(s); appendFileSync(this.file, s + '\n'); if (this.noisy) console.log(`[${this.name}] ${s}`); }
    async open(q = process.env.QUERY || '') { await this.page.goto(`http://127.0.0.1:${port}/${q}`, { waitUntil: 'load' }); }
    async shot(label) { const f = join(OUT, `${this.name}-${String(++this.n).padStart(2, '0')}-${label}.jpg`); try { await this.page.evaluate(() => new Promise(r => { window.__draw = true; let n = 0; const t = performance.now(); const f = () => ++n < 8 && performance.now() - t < 1500 ? requestAnimationFrame(f) : r(); requestAnimationFrame(f); })); await sleep(250); await this.page.screenshot({ path: f, type: 'jpeg', quality: 70 }); await this.page.evaluate(d => { window.__draw = d; }, !this.dark); note(`[${this.name}] shot ${label}`); } catch (e) { note(`[${this.name}] shot ${label} failed: ${e.message}`); } }
    // Coordinates of the game's 640x480 menus.
    async at(x, y) { const r = await this.page.evaluate(() => { const c = document.getElementById('canvas').getBoundingClientRect(); return [c.left, c.top, c.width, c.height]; }); const s = Math.min(r[2] / 640, r[3] / 480); return [r[0] + (r[2] - 640 * s) / 2 + x * s, r[1] + (r[3] - 480 * s) / 2 + y * s]; }
    // A new screen only knows where the mouse is once it moves.
    async click(x, y) { const [px, py] = await this.at(x, y); await this.page.mouse.move(px + 5, py + 2); await this.page.mouse.move(px, py); await sleep(120); await this.page.mouse.down(); await sleep(90); await this.page.mouse.up(); await sleep(150); }
    async key(k, ms = 80) { await this.page.keyboard.down(k); await sleep(ms); await this.page.keyboard.up(k); await sleep(60); }
    async type(s) { for (const c of s) { await this.page.keyboard.press(c === ' ' ? 'Space' : c, { delay: 40 }); await sleep(30); } }
    async waitLog(re, ms = 60000, from = 0) { const t = Date.now(); while (Date.now() - t < ms) { const l = this.log.slice(from).find(s => re.test(s)); if (l) return l; await sleep(100); } throw new Error(`[${this.name}] no ${re} in ${ms / 1000} s`); }
    async close() { try { await this.browser.close(); } catch (e) { this.browser.process()?.kill('SIGKILL'); } }
    // A smaller picture once the game runs: the processor draws it here.
    async quiet(on = true) { this.dark = on; await this.page.evaluate(d => { window.__draw = d; }, !on); }
    async shrink(w = 640, h = 480) { Object.assign(this, { w, h }); await this.page.setViewport({ width: w, height: h }); await sleep(400); }
    // The console, which a multiplayer game opens with Shift and the key under Esc.
    async console(cmd) { const k = this.page.keyboard, tilde = async () => { await k.down('Shift'); await sleep(60); await this.key('Backquote'); await k.up('Shift'); await sleep(350); }; await tilde(); await this.type(cmd); await sleep(150); await this.key('Enter'); await sleep(250); await tilde(); }
    // The test build's hooks (testhook.inc).
    async hook(name, ...args) { return this.page.evaluate((n, a) => { const r = Module['_jkTest_' + n](...a); return n === 'State' ? JSON.parse(Module.UTF8ToString(r)) : ['Things', 'Inv', 'World', 'Part', 'Anims'].includes(n) ? Module.UTF8ToString(r) : r; }, name, args); }
    async state() { return this.hook('State'); }
    async things() { const m = new Map(); for (const l of (await this.hook('Things')).split('\n')) { if (!l) continue; const [i, type, guid, tmpl, x, y, z, hp, flags, sector] = l.split('\t'); m.set(Number(i), { i: Number(i), type: Number(type), guid: Number(guid), tmpl, pos: [x, y, z].map(Number), hp: Number(hp), flags: Number(flags), sector: Number(sector) }); } return m; }
    async pickFolder() { const i = await this.page.$('#gamedir'); await i.uploadFile(GAME); }
}
