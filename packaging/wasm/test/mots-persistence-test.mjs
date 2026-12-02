// Regression tests for JK-vs-MotS web persistence isolation, /controls IDBFS
// import/migration, and the dual-game "Play JKDF2" saved-files picker in
// packaging/wasm/index.html and packaging/wasm/move-out.html.
//
//   node packaging/wasm/test/mots-persistence-test.mjs

import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';

const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
const moveOutHtml = readFileSync(new URL('../move-out.html', import.meta.url), 'utf8');

function cut(src, from, to) {
    const a = src.indexOf(from), b = src.indexOf(to, a);
    assert.ok(a > 0 && b > a, 'missing snippet: ' + from);
    return src.substring(a, b);
}

const GAME_NAMES = { jk1: 'Jedi Knight', mots: 'Mysteries of the Sith' };

const savesCode = cut(html, '      var SAVE_DIRS = ', '      // ---- Mods: folders the engine loads');
const rawMouseCode = cut(html, '      var RAW_MOUSE_PLAYED = ', '      // Where page zoom changes');
const moveLabelsCode = cut(html, '      var MOVE_LABELS = {', '      function moveLabels(');
const moveOutCode = cut(moveOutHtml, '      var KNOWN_DBS = ', '      // The databases to move.');
const pickerSavedCode =
    cut(html, '      var savedNote = ', '      try { saveOption.checked = ') +
    cut(html, '      function forgetSaved(', '      // Asks for a folder to keep') +
    cut(html, '      function hideSaved() {', '      function startSaved(') +
    cut(html, "      playSaved.addEventListener('click'", '      // Play JKDF2 opens the folder prompt');

// In-memory BroadcastChannel hub shared across simulated tabs.
function createBroadcastHub() {
    const channels = new Map();
    return class FakeBroadcastChannel {
        constructor(name) {
            this.name = name;
            this.onmessage = null;
            this.closed = false;
            if (!channels.has(name)) channels.set(name, new Set());
            channels.get(name).add(this);
        }
        postMessage(data) {
            if (this.closed) return;
            for (const peer of channels.get(this.name) || []) {
                if (peer !== this && !peer.closed && typeof peer.onmessage === 'function')
                    peer.onmessage({ data });
            }
        }
        close() {
            this.closed = true;
            const set = channels.get(this.name);
            if (set) set.delete(this);
        }
    };
}

// Simulated Emscripten MEMFS + IDBFS backed by a shared IndexedDB-like map.
function makeTabEnv(BroadcastChannel, idbBacking, { watchEmbed = false, jkWatchRoom = null } = {}) {
    const dirs = new Set(['/']);
    const files = new Map();
    const mounts = [];
    const runDeps = new Set();
    let syncLoads = 0, syncStores = 0;

    function norm(p) { return p.replace(/\/+/g, '/').replace(/\/$/, '') || '/'; }
    function mkdirTree(p) {
        const parts = norm(p).split('/').filter(Boolean);
        let cur = '';
        for (const part of parts) {
            cur += '/' + part;
            dirs.add(cur);
        }
    }
    function readdir(p) {
        const prefix = norm(p) + '/';
        const out = new Set(['.', '..']);
        for (const d of dirs) {
            if (d.startsWith(prefix)) {
                const rest = d.substring(prefix.length);
                if (rest && !rest.includes('/')) out.add(rest);
            }
        }
        for (const f of files.keys()) {
            if (f.startsWith(prefix)) {
                const rest = f.substring(prefix.length);
                if (rest && !rest.includes('/')) out.add(rest);
            }
        }
        return Array.from(out);
    }

    const IDBFS = {
        syncfs(mount, populate, callback) {
            const root = mount.mountpoint;
            if (populate) {
                syncLoads++;
                const stored = idbBacking.get(root) || new Map();
                for (const [rel, bytes] of stored.entries()) {
                    const full = root + '/' + rel;
                    mkdirTree(full.substring(0, full.lastIndexOf('/')));
                    files.set(full, new Uint8Array(bytes));
                }
            } else {
                syncStores++;
                const stored = new Map();
                const prefix = root + '/';
                for (const [full, bytes] of files.entries()) {
                    if (full.startsWith(prefix))
                        stored.set(full.substring(prefix.length), new Uint8Array(bytes));
                }
                idbBacking.set(root, stored);
            }
            callback(null);
        },
    };

    const FS = {
        filesystems: { IDBFS },
        mkdirTree,
        readdir,
        mount(type, opts, mountpoint) {
            // Mirror IDBFS constraint: mounting over pre-populated files would shadow or collide.
            const existing = readdir(mountpoint).filter(n => n !== '.' && n !== '..');
            assert.deepEqual(existing, [], 'mountpoint must be empty before IDBFS mount: ' + mountpoint);
            mounts.push({ type, opts, mountpoint });
        },
        writeFile(path, data) {
            const full = norm(path);
            mkdirTree(full.substring(0, full.lastIndexOf('/')));
            files.set(full, data instanceof Uint8Array ? data : new TextEncoder().encode(String(data)));
            // Mirror autoPersist triggering IDBFS.syncfs(..., false, ...) for mounted save dirs.
            const m = mounts.find(entry => full.startsWith(entry.mountpoint + '/'));
            if (m && m.opts && m.opts.autoPersist)
                IDBFS.syncfs(m, false, () => {});
        },
        readText(path) {
            const bytes = files.get(norm(path));
            return bytes ? new TextDecoder().decode(bytes) : null;
        },
        syncfs(populate, callback) {
            let pending = mounts.length;
            if (!pending) return callback(null);
            for (const m of mounts) {
                IDBFS.syncfs(m, populate, err => {
                    if (--pending === 0) callback(err);
                });
            }
        },
    };

    const banner = { hidden: true };
    const document = {
        getElementById(id) {
            assert.equal(id, 'saves-elsewhere');
            return banner;
        },
    };
    const Module = {
        addRunDependency(dep) { runDeps.add(dep); },
        removeRunDependency(dep) { runDeps.delete(dep); },
    };
    if (jkWatchRoom) Module.jkWatchRoom = jkWatchRoom;

    const warnings = [], logs = [];
    const fakeConsole = {
        warn: msg => warnings.push(msg),
        log: msg => logs.push(msg),
    };

    const api = new Function(
        'BroadcastChannel', 'watchEmbed', 'Module', 'GAME_NAMES', 'document', 'console',
        savesCode + '\nreturn { SAVE_DIRS, gameForRoot, gameSaveDirs, mountSaves, splitPickedControls, importPlayers, importControls, isElsewhere: () => savesElsewhere };'
    )(BroadcastChannel, watchEmbed, Module, GAME_NAMES, document, fakeConsole);

    return { FS, IDBFS, Module, banner, mounts, files, runDeps, warnings, logs, stats: () => ({ syncLoads, syncStores }), ...api };
}

const tests = [];
const test = (name, fn) => tests.push({ name, fn });

test('SAVE_DIRS, RAW_MOUSE_PLAYED, MOVE_LABELS and move-out.html include /jk1/controls and /mots/controls', () => {
    const RAW_MOUSE_PLAYED = new Function(rawMouseCode + '\nreturn RAW_MOUSE_PLAYED;')();
    const MOVE_LABELS = new Function(moveLabelsCode + '\nreturn MOVE_LABELS;')();
    const { KNOWN_DBS, movable } = new Function(moveOutCode + '\nreturn { KNOWN_DBS, movable };')();
    const BroadcastChannel = createBroadcastHub();
    const tab = makeTabEnv(BroadcastChannel, new Map());

    const expected = ['/jk1/player', '/mots/player', '/jk1/controls', '/mots/controls', '/jk1/persist', '/mots/persist'];
    assert.deepEqual(tab.SAVE_DIRS, expected);
    assert.deepEqual(RAW_MOUSE_PLAYED, expected);
    for (const dir of expected) {
        assert.ok(typeof MOVE_LABELS[dir] === 'string' && MOVE_LABELS[dir].length > 0, 'MOVE_LABELS has ' + dir);
        assert.ok(KNOWN_DBS.includes(dir), 'KNOWN_DBS has ' + dir);
        assert.equal(movable(dir), true, 'movable accepts ' + dir);
    }
    assert.equal(movable('/mots/other'), false);
    assert.equal(movable('jkdf2mp-kept-folders'), false);
    assert.deepEqual(tab.gameSaveDirs('/mots/'), ['/mots/player', '/mots/controls', '/mots/persist']);
    assert.deepEqual(tab.gameSaveDirs('/jk1/'), ['/jk1/player', '/jk1/controls', '/jk1/persist']);
});

test('Bug 1D: JK or Demo in Tab B never silences MotS saves in Tab A, while a second playing MotS tab does', () => {
    const BroadcastChannel = createBroadcastHub();
    const idb = new Map();

    // Tab A starts playing Mysteries of the Sith.
    const motsA = makeTabEnv(BroadcastChannel, idb);
    motsA.mountSaves(motsA.FS, [], '/mots/', []);
    assert.deepEqual(motsA.mounts.map(m => m.mountpoint), ['/mots/player', '/mots/controls', '/mots/persist']);
    assert.equal(motsA.isElsewhere(), false);
    assert.equal(motsA.banner.hidden, true);

    // Tab B starts Jedi Knight (or the Free Demo, which mounts '/jk1/').
    const jkB = makeTabEnv(BroadcastChannel, idb);
    jkB.mountSaves(jkB.FS, [], '/jk1/', []);
    assert.deepEqual(jkB.mounts.map(m => m.mountpoint), ['/jk1/player', '/jk1/controls', '/jk1/persist']);

    // Tab A must still own MotS saves and write to IndexedDB!
    assert.equal(motsA.isElsewhere(), false, 'JK tab must not steal MotS save lock');
    assert.equal(motsA.banner.hidden, true);
    motsA.FS.writeFile('/mots/player/Kyle/Kyle.plr', 'bind 0 211 0x0');
    assert.equal(new TextDecoder().decode(idb.get('/mots/player').get('Kyle/Kyle.plr')), 'bind 0 211 0x0');

    // Tab B also writes its own JK saves without touching /mots/*.
    assert.equal(jkB.isElsewhere(), false);
    jkB.FS.writeFile('/jk1/player/Jan/Jan.plr', 'jk1-bind');
    assert.equal(new TextDecoder().decode(idb.get('/jk1/player').get('Jan/Jan.plr')), 'jk1-bind');
    assert.equal(new TextDecoder().decode(idb.get('/mots/player').get('Kyle/Kyle.plr')), 'bind 0 211 0x0');

    // Now Tab C starts PLAYING MotS: Tab A yields MotS saves to Tab C, while JK Tab B is unaffected.
    const motsC = makeTabEnv(BroadcastChannel, idb);
    motsC.mountSaves(motsC.FS, [], '/mots/', []);
    assert.equal(motsA.isElsewhere(), true, 'second playing MotS tab takes MotS saves');
    assert.equal(motsA.banner.hidden, false);
    assert.equal(jkB.isElsewhere(), false, 'JK tab stays active when another MotS tab opens');

    // Stale writes in Tab A are now ignored so Tab C's saves cannot be overwritten.
    motsC.FS.writeFile('/mots/player/Kyle/Kyle.plr', 'new-mots-bind');
    motsA.FS.writeFile('/mots/player/Kyle/Kyle.plr', 'stale-tab-a-bind');
    assert.equal(new TextDecoder().decode(idb.get('/mots/player').get('Kyle/Kyle.plr')), 'new-mots-bind');
});

test('Bug 1D: Full-tab spectator (Module.jkWatchRoom) and watchEmbed load saves read-only without taking lock', () => {
    const BroadcastChannel = createBroadcastHub();
    const idb = new Map([
        ['/mots/player', new Map([['Mara/Mara.plr', new TextEncoder().encode('saved-force-binds')]])],
        ['/mots/persist', new Map([['registry.json', new TextEncoder().encode('{"playerShortName":"Mara"}')]])],
    ]);

    // Active MotS player in Tab A.
    const playTab = makeTabEnv(BroadcastChannel, idb);
    playTab.mountSaves(playTab.FS, [], '/mots/', []);
    assert.equal(playTab.isElsewhere(), false);

    // Full-tab spectator in Tab B (Module.jkWatchRoom set, watchEmbed false).
    const watchTab = makeTabEnv(BroadcastChannel, idb, { watchEmbed: false, jkWatchRoom: 'mots-room-1' });
    watchTab.mountSaves(watchTab.FS, [], '/mots/', []);
    assert.equal(watchTab.isElsewhere(), true, 'full-tab spectator starts read-only');
    assert.equal(watchTab.FS.readText('/mots/player/Mara/Mara.plr'), 'saved-force-binds', 'spectator still populates saved binds');
    assert.equal(playTab.isElsewhere(), false, 'full-tab spectator must not broadcast saves-taken');
    assert.equal(playTab.banner.hidden, true);

    // Embedded spectator in Tab C (watchEmbed true).
    const embedTab = makeTabEnv(BroadcastChannel, idb, { watchEmbed: true });
    embedTab.mountSaves(embedTab.FS, [], '/mots/', []);
    assert.equal(embedTab.isElsewhere(), true);
    assert.equal(playTab.isElsewhere(), false);

    // Any accidental write inside spectator MEMFS never persists to IndexedDB.
    const storesBefore = watchTab.stats().syncStores;
    watchTab.FS.writeFile('/mots/player/Mara/Mara.plr', 'clobbered-by-viewer');
    watchTab.FS.syncfs(false, () => {});
    assert.equal(watchTab.stats().syncStores, storesBefore);
    assert.equal(new TextDecoder().decode(idb.get('/mots/player').get('Mara/Mara.plr')), 'saved-force-binds');
});

test('Failed save load keeps the previous tab writing and all new-tab changes local', () => {
    const broadcast = createBroadcastHub();
    const idb = new Map();
    const playing = makeTabEnv(broadcast, idb);
    playing.mountSaves(playing.FS, [], '/mots/', []);
    playing.FS.writeFile('/mots/controls/custom.ctm', 'stored');

    const failed = makeTabEnv(broadcast, idb);
    const syncfs = failed.FS.syncfs;
    failed.FS.syncfs = (populate, done) => populate ? done(new Error('unavailable')) : syncfs(false, done);
    failed.mountSaves(failed.FS, [], '/mots/', [{ path: 'other.ctm', data: 'picked' }]);
    assert.equal(failed.runDeps.size, 0);
    assert.equal(failed.FS.readText('/mots/controls/other.ctm'), 'picked');
    failed.FS.writeFile('/mots/controls/custom.ctm', 'local');
    failed.FS.syncfs(false, () => {});
    assert.equal(failed.stats().syncStores, 0);
    assert.equal(playing.isElsewhere(), false);
    assert.equal(new TextDecoder().decode(idb.get('/mots/controls').get('custom.ctm')), 'stored');
});

test('Bug 1E: splitPickedControls + importControls mounts IDBFS cleanly and preserves existing browser control sets', () => {
    const BroadcastChannel = createBroadcastHub();
    const idb = new Map([
        ['/mots/controls', new Map([
            ['set0000.ctm', new TextEncoder().encode('browser-custom-set0000')],
            ['ms sidewinder gamepad.ctm', new TextEncoder().encode('browser-edited-gamepad')],
        ])],
    ]);

    const tab = makeTabEnv(BroadcastChannel, idb);
    const enc = s => new TextEncoder().encode(s);
    const rawLoaded = [
        { path: '/mots/episode/jkm.goo', data: enc('goo') },
        { path: '/mots/Controls/MS SIDEWINDER GAMEPAD.CTM', data: enc('retail-gamepad') },
        { path: '/mots/controls/set0000.ctm', data: enc('retail-set0000') },
        { path: '/mots/Controls/CH FLIGHTSTICK PRO.CTM', data: enc('retail-flightstick') },
        { path: '/mots/Controls/joystick/first.ctm', data: enc('first') },
        { path: '/mots/Controls/joystick/second.ctm', data: enc('second') },
    ];

    const split = tab.splitPickedControls(rawLoaded, '/mots/');
    assert.deepEqual(split.loaded.map(e => e.path), ['/mots/episode/jkm.goo']);
    assert.deepEqual(split.controls.map(e => e.path), [
        'MS SIDEWINDER GAMEPAD.CTM',
        'set0000.ctm',
        'CH FLIGHTSTICK PRO.CTM',
        'joystick/first.ctm',
        'joystick/second.ctm',
    ]);

    // Populate non-save files before mountSaves, exactly as Module.preRun does.
    for (const e of split.loaded) tab.FS.writeFile(e.path, e.data);
    tab.mountSaves(tab.FS, [], '/mots/', split.controls);

    assert.equal(tab.runDeps.size, 0, 'saves run dependency resolved');
    assert.equal(tab.FS.readText('/mots/controls/joystick/first.ctm'), 'first');
    assert.equal(tab.FS.readText('/mots/controls/joystick/second.ctm'), 'second');
    assert.equal(tab.FS.readText('/mots/controls/set0000.ctm'), 'browser-custom-set0000', 'existing set0000.ctm kept');
    assert.equal(tab.FS.readText('/mots/controls/ms sidewinder gamepad.ctm'), 'browser-edited-gamepad', 'case-different existing CTM kept');
    assert.equal(tab.FS.readText('/mots/controls/CH FLIGHTSTICK PRO.CTM'), 'retail-flightstick', 'new retail CTM imported');
    assert.equal(new TextDecoder().decode(idb.get('/mots/controls').get('CH FLIGHTSTICK PRO.CTM')), 'retail-flightstick', 'imported CTM persisted to IDBFS');
});

test('Bug 3C: Play JKDF2 offers launch buttons for both saved games when jk1 and mots are both saved', async () => {
    function makeEl(text = '') {
        const listeners = {};
        const classes = new Set();
        return {
            hidden: true,
            disabled: false,
            textContent: text,
            focused: false,
            classList: {
                add: c => classes.add(c),
                remove: c => classes.delete(c),
                toggle: (c, on) => { if (on) classes.add(c); else classes.delete(c); },
                contains: c => classes.has(c),
            },
            addEventListener: (type, fn) => { listeners[type] = fn; },
            click: () => { if (listeners.click) listeners.click(); },
            focus: function() { this.focused = true; },
        };
    }

    function harness(initialSaved) {
        const saved = { ...initialSaved };
        const forgotten = [];
        const started = [];
        const savedText = makeEl();
        const removeBtn = makeEl('Remove them');
        const savedNote = {
            ...makeEl(),
            querySelector(sel) { return sel === '.saved-text' ? savedText : removeBtn; },
        };
        const playSaved = makeEl('Play with saved files');
        const playSavedOther = makeEl('Play with saved files');
        const chooseButton = makeEl('Choose game folder');
        const actions = { hidden: false };
        const pickerTitle = makeEl();
        const picker = {
            open: true,
            classList: makeEl().classList,
            querySelector(sel) { assert.equal(sel, '.actions.picker-intro'); return actions; },
        };
        const gameFiles = {
            async info(game) { return saved[game] || null; },
            async forget(game) { delete saved[game]; forgotten.push(game); },
        };
        const document = {
            getElementById(id) {
                if (id === 'saved-files') return savedNote;
                if (id === 'play-saved') return playSaved;
                if (id === 'play-saved-other') return playSavedOther;
                throw new Error('unexpected id: ' + id);
            },
        };
        const fn = new Function(
            'document', 'chooseButton', 'keptReady', 'keptFolder', 'keptStore', 'gameFiles',
            'picker', 'readingFolder', 'modChoice', 'pickerTitle', 'GAME_NAMES',
            'megabytes', 'savedDay', 'startSaved',
            pickerSavedCode + '\nreturn { offerSaved, hideSaved, forgetSaved };'
        );
        const api = fn(
            document, chooseButton, Promise.resolve(), {}, { remove: async () => {} }, gameFiles,
            picker, false, { hidden: true }, pickerTitle, GAME_NAMES,
            b => Math.round(b / 1048576) + ' MB', () => 'today', game => started.push(game)
        );
        return { ...api, playSaved, playSavedOther, savedNote, savedText, removeBtn, chooseButton, started, forgotten };
    }

    // Case 1: Both jk1 (newer) and mots (older) are saved; user clicks "Play JKDF2" (want = null).
    const both = harness({
        jk1: { game: 'jk1', time: 2000, bytes: 250 * 1048576 },
        mots: { game: 'mots', time: 1000, bytes: 500 * 1048576 },
    });
    await both.offerSaved(null, false);
    assert.equal(both.playSaved.hidden, false);
    assert.equal(both.playSavedOther.hidden, false);
    assert.equal(both.playSaved.textContent, 'Play Jedi Knight');
    assert.equal(both.playSavedOther.textContent, 'Play Mysteries of the Sith');
    assert.ok(both.savedText.textContent.includes('Jedi Knight') && both.savedText.textContent.includes('Mysteries of the Sith'));

    // Clicking the second button launches Mysteries of the Sith Main Menu directly!
    both.playSavedOther.click();
    assert.deepEqual(both.started, ['mots']);
    both.playSaved.click();
    assert.deepEqual(both.started, ['mots', 'jk1']);

    // Clicking "Remove them" removes both saved games and hides both buttons.
    both.removeBtn.click();
    assert.deepEqual(both.forgotten, ['jk1', 'mots']);
    assert.equal(both.playSaved.hidden, true);
    assert.equal(both.playSavedOther.hidden, true);

    // Case 2: Only MotS is saved (want = null).
    const motsOnly = harness({
        mots: { game: 'mots', time: 3000, bytes: 500 * 1048576 },
    });
    await motsOnly.offerSaved(null, false);
    assert.equal(motsOnly.playSaved.hidden, false);
    assert.equal(motsOnly.playSavedOther.hidden, true);
    assert.equal(motsOnly.playSaved.textContent, 'Play Mysteries of the Sith');
    motsOnly.playSaved.click();
    assert.deepEqual(motsOnly.started, ['mots']);

    // Case 3: Room-specific folderOnly prompt (want = { game: 'mots' }, start = false) with both saved.
    const roomOnly = harness({
        jk1: { game: 'jk1', time: 5000, bytes: 250 * 1048576 },
        mots: { game: 'mots', time: 1000, bytes: 500 * 1048576 },
    });
    await roomOnly.offerSaved({ game: 'mots', room: 'Sith: Asteroid' }, false);
    assert.equal(roomOnly.playSaved.hidden, false);
    assert.equal(roomOnly.playSavedOther.hidden, true);
    assert.equal(roomOnly.playSaved.textContent, 'Play with saved files');
    roomOnly.playSaved.click();
    assert.deepEqual(roomOnly.started, ['mots']);
});

let failed = 0;
for (const t of tests) {
    try {
        await t.fn();
        console.log('ok   ' + t.name);
    } catch (err) {
        failed++;
        console.error('FAIL ' + t.name);
        console.error(err);
    }
}
if (failed) process.exit(1);
console.log('all ' + tests.length + ' passed');
