// Offline tests of the actual room page with a minimal DOM and a mixed lobby.
// node packaging/wasm/test/campaign-lobby-test.mjs
import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
import { makeGob } from './helpers.mjs';

const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
function cut(from, to) {
    const a = html.indexOf(from), b = html.indexOf(to, a);
    assert.ok(a > 0 && b > a, 'index.html has ' + from);
    return html.substring(a, b);
}
const code = [
    cut('      var NETCODE = ', '      var room = document.'),
    cut('      function cleanStatus(', '      // The Imperial relay\'s games a room lists'),
    cut('      function roomGameList(', '      // The relay\'s games with the lobby'),
    cut('      var RETAIL_LEVELS = {', '      // The dots around a table'),
    cut('      function gameTable(', '      // Host first,'),
    cut('      function gameList(', '      function renderRoster('),
    cut('      function quickJoinGame(', '      // Join and Host start'),
    cut('      function roomWant(', '      function roomAction('),
    cut('      function watchList(', '      // Watches a game, by its room id'),
    cut('      var joinLive = ', '      // Pointing at a room'),
    cut('      function a2QuickPick(', '      // Join: the open game'),
    cut('      function a2Btn(', '      // ---- When games are played')
].join('\n');
const elements = [], notes = [], opened = [], actions = [];
const lobbyLive = { room: 'sith-asteroid', seen: {} };
const env = {
    lobbyLive, GAME_NAMES: { jk1: 'JK', mots: 'MotS' }, Module: {}, window: {}, watchLive: { id: 0 },
    history: { replaceState() {} }, roomAction(...args) { actions.push(args); }, location: { hash: '#join-15' }, openRoom: key => opened.push(key),
    roomImperial: () => [], gameNumber: i => 'Game ' + (i + 1), showRoomNote: text => notes.push(text),
    phoneNote: () => false, watchSoundAsVideo() {}, a2Title(g) { return g.name; },
    gameLive: () => null, seatDots() {}, playerList() {}, plural: n => String(n), watchTag() {},
    el(tag, cls, textContent) {
        const e = { tag, cls, textContent, dataset: {}, append() {}, setAttribute() {}, addEventListener() {}, classList: { add() {} } };
        elements.push(e);
        return e;
    }
};
const p = new Function(...Object.keys(env), code +
    '\nreturn { cleanStatus, NETCODE, quickJoinGame, a2QuickPick, gameTable, gameList, canWatch, roomWant, joinFromLink, a2Acts, joinStop };'
)(...Object.values(env));
const normal = { game: 'mots', net: p.NETCODE, max: 8, players: 1, name: 'Campaign co-op', id: 3 };
const rebel = { ...normal, id: 15, players: 6, name: 'Base', campaign: 1, spect: 1, feed: 1,
                episode: 'JKM.goo', map: 's1l1_rebelbase.jkl' };
const nar = { ...normal, id: 21, game: 'jk1', episode: 'JK1', map: '01NARSHADDA.JKL', campaign: 1 };
// A lobby that doesn't mark campaigns leaves the field out.
const unmarked = { ...rebel, campaign: undefined };
// Experimental Co-op, hosted in a browser from Host, Advanced: the co-op mode
// flag, but no campaign record. An ordinary game, whatever it's played on.
const experimental = { mode: 0x10000, at: 1, nocount: 'coop' };
lobbyLive.status = p.cleanStatus({ games: [
    rebel,
    { ...normal, id: 16, players: 2, live: { mode: 0x10000, at: 1 } },
    { ...normal, id: 17, players: 2, multiModeFlags: 0x10000 },
    { ...normal, id: 18, players: 7, locked: true },
    { ...normal, id: 19, players: 7, net: p.NETCODE + 1 },
    { ...normal, id: 20, players: 8 },
    { ...normal, players: 5, live: { at: 1, nocount: 'coop' } },
    nar,
    { ...unmarked, id: 22 },
    { ...unmarked, id: 23, mode: 4, locked: true },
    { ...unmarked, id: 24, players: 3, live: experimental },
    { ...unmarked, id: 25, mode: 0x10004 },
    { ...rebel, id: 26, players: 3, campaign: 0, mode: 0x10004 },
    { ...rebel, id: 27, episode: 'Custom.goo', map: 'custom.jkl' }
] });
const games = lobbyLive.status.games;
assert.deepEqual(games.filter(g => g.campaign).map(g => g.id), [15, 21, 22, 25, 27]);
assert.deepEqual(games.filter(g => g.unverified).map(g => g.id), [22, 25]);
assert.equal(p.quickJoinGame().id, 3);
assert.equal(p.a2QuickPick('sith-asteroid').g.id, 3);
assert.equal(p.canWatch(games[0]), false);
assert.equal(p.a2Acts({ g: games[0] }, false).length, 1);
assert.equal(p.a2Acts({ g: games[0] }, false)[0].textContent, 'Join');
for (const draw of [() => p.gameTable(games[0], 0), () => p.gameList([games[0]])]) {
    elements.length = 0;
    draw();
    assert.ok(elements.some(e => /Co-op/.test(e.textContent)));
    assert.ok(elements.some(e => e.dataset.join === 15));
    assert.ok(!elements.some(e => e.dataset.watch));
}
assert.equal(p.canWatch(games[8]), false);
assert.equal(p.joinStop(games[8]), null);
assert.equal(p.joinStop(games[13]), 'Unsupported campaign');
// Experimental Co-op on a stock campaign level: Join and Watch, as before.
assert.equal(p.canWatch(games[10]), true);
assert.deepEqual(p.a2Acts({ g: games[10] }, false).map(b => b.textContent), ['Join', 'Watch']);
assert.equal(p.roomWant('join', 24).coop, undefined);
assert.equal(env.Module.jkJoinStraight, 24);
for (const game of [undefined, 'other']) {
    const g = p.cleanStatus({ games: [{ ...nar, game }] }).games[0];
    assert.equal(g.campaign, true);
    assert.equal(p.joinStop(g), 'Unsupported campaign');
}
for (const change of [{ map: 'other.jkl' }, { episode: 'JK1.gob' }, { mod: 'SBX' },
                      { net: p.NETCODE + 1 }, { players: rebel.max }, { id: 1e9 }]) {
    const status = lobbyLive.status;
    const changed = { ...rebel, ...change };
    lobbyLive.status = p.cleanStatus({ games: [changed] });
    assert.equal(p.roomWant('join', changed.id), null, JSON.stringify(change));
    assert.equal(env.Module.jkJoinRoom, undefined);
    assert.equal(env.Module.jkJoinStraight, undefined);
    lobbyLive.status = status;
}
assert.deepEqual(p.roomWant('host-coop').coop, { host: true });
assert.deepEqual(p.roomWant('join', '15').coop, { id: 15, map: rebel.map });
assert.equal(env.Module.jkJoinRoom, 15);
assert.equal(env.Module.jkJoinStraight, 15);
assert.equal(p.roomWant('join', 21), null, 'wrong game');
assert.ok(p.joinFromLink());
assert.deepEqual(opened, ['sith-asteroid']);
assert.deepEqual(actions, [['join', 15, 'Campaign co-op', true]]);
env.location.hash = '#join-22';
assert.ok(p.joinFromLink());
assert.equal(actions.length, 1, 'unverified link needs an explicit Join');
assert.match(notes.at(-1), /unverified/);
assert.equal(p.roomWant('join', 3).coop, undefined, 'ordinary game after backing out');
assert.equal(env.Module.jkJoinStraight, 3);
lobbyLive.room = 'bespin-demo';
assert.equal(p.roomWant('host-coop'), null);
assert.equal(p.roomWant('join', 15), null);
lobbyLive.room = 'nar-shaddaa';
assert.deepEqual(p.roomWant('join', 21).coop, { id: 21, map: nar.map });
assert.equal(p.roomWant('host-coop').game, 'jk1');
assert.equal(env.Module.jkJoinRoom, undefined);
assert.equal(env.Module.jkJoinStraight, undefined);
assert.match(html, /data-a2-coop>Host Co-op/);
assert.match(html, /data-act="host-coop" hidden>Host Co-op/);
console.log('Both stock campaigns, mixed tables, Play, Quick Join, Watch, demo and direct links passed');

// Exercise the actual picker through preRun with synthetic archives. The file
// picker, persistent storage, engine and renderer are not needed for this.
const pickerCode = [
    cut('      var REQUIRED_JK', '      function loadEngine'),
    cut('      var MOD_RESOURCE_DIRS', '      // ---- Which files each mod changes'),
    cut('      async function gobTable', '      // A graphics pack is optional'),
    cut('      async function readFileBytes', '      // Waits for onFolderPicked'),
    cut('      function campaignEpisode(', '      // A game of the free demo'),
    cut('      var RETAIL_LEVELS = {', '      function isFull('),
    cut('      function levelInCampaign(', '      // The dots around a table'),
].join('\n');

async function pick(game, coop, { omit, extra = [], args = [], cancel, fromLink, broken } = {}) {
    const paths = [], errors = [], prompts = [];
    let launched = false;
    const Module = {
        arguments: args, preRun: [],
        FS: { mkdirTree() {}, writeFile(path) { paths.push(path); } }
    };
    const mocks = {
        Module, GAME_NAMES: env.GAME_NAMES, ENGINE: 'asyncify', indexedDB: undefined, gameFiles: null,
        pickerWant: { game, coop, fromLink }, pickerTitle: {}, keptFolder: {}, readingFolder: false,
        console: { log() {} }, picker: { close() {} }, chooseButton: { setAttribute() {} },
        openPicker() {}, removedMods: () => [], modKey: m => m.name,
        showPickerProgress() {}, showPickerResult: text => errors.push(text), timeLeft() {}, megabytes() {},
        chooseMods(mods, saved) { prompts.push([mods.length, saved.length]); return cancel ? null : []; },
        splitPickedControls: loaded => ({ loaded }), mountSaves() {}, hideZone() {}, notePlayed() {},
        loadEngine() { launched = true; Module.preRun.forEach(f => f()); },
    };
    const f = new Function(...Object.keys(mocks), pickerCode + '\nreturn { onFolderPicked, REQUIRED_JK, REQUIRED_MOTS };')(
        ...Object.values(mocks));
    const files = (game === 'mots' ? f.REQUIRED_MOTS : f.REQUIRED_JK).concat(extra).map(path => {
        const names = ['episode.jk', game === 'mots' ? 'JKL\\S1L1_REBELBASE.JKL' : 'jkl/01narshadda.jkl'];
        const bytes = broken ? Buffer.from('incomplete') :
            makeGob(names.filter(name => name !== omit).map(name => ({ name, bytes: Buffer.from('fixture') })));
        const file = new Blob([bytes]);
        file.webkitRelativePath = 'Game/' + path.toUpperCase();
        return file;
    });
    await f.onFolderPicked(files, true, null);
    return { Module, launched, paths, errors, prompts };
}
for (const g of [nar, rebel]) {
    const join = { id: g.id, map: g.map };
    const archive = g.game === 'mots' ? 'episode/JKM.goo' : 'episode/JK1.gob';
    const extension = archive.slice(-4);
    const host = await pick(g.game, { host: true }, { extra: ['mod/other' + extension] });
    assert.ok(host.launched && host.Module.jkCoopReady && host.Module.jkCoopHost);
    assert.deepEqual(host.prompts, [[0, 0]]);
    assert.equal(host.Module.jkCoopJoin, undefined);
    assert.ok(host.paths.includes('/' + g.game + '/' + archive));
    assert.ok(!host.paths.some(path => /other/i.test(path)));
    assert.equal(host.Module.arguments.includes('-motsCompat'), g.game === 'mots');
    const peer = await pick(g.game, join, { fromLink: true });
    assert.ok(peer.launched && peer.Module.jkCoopReady);
    assert.equal(peer.Module.jkCoopJoin, g.id);
    assert.equal(peer.Module.jkCoopHost, undefined);
    assert.deepEqual(peer.prompts, []);
    const ordinary = await pick(g.game);
    assert.ok(ordinary.launched && ordinary.Module.jkCoopReady);
    assert.equal(ordinary.Module.jkCoopHost, undefined);
    assert.equal(ordinary.Module.jkCoopJoin, undefined);
    const has = ordinary.Module.jkCoopHasLevel;
    assert.ok(has(g.episode, g.map));
    assert.ok(!has('bad', g.map) && !has(g.episode, 'wrong.jkl') && !has(g.episode, '../' + g.map));
    const rejected = await pick(g.game, { ...join, map: 'missing.jkl' });
    assert.ok(!rejected.launched && rejected.errors.length);
    for (const options of [{ broken: true }, { omit: 'episode.jk' }, { extra: [archive] }, { args: ['-path', 'mod'] }]) {
        const bad = await pick(g.game, join, options);
        assert.ok(!bad.launched && bad.errors.length);
    }
    const cancel = await pick(g.game, { host: true }, { cancel: true });
    assert.ok(!cancel.launched && !cancel.Module.jkCoopHost);
    const mp = await pick(g.game, undefined, { broken: true });
    assert.ok(mp.launched && !mp.Module.jkCoopReady && !mp.Module.jkCoopHasLevel(g.episode, g.map));
}
console.log('Local JK and MotS data, stock-only startup, host and join intents, cancelled picks and invalid files passed');
