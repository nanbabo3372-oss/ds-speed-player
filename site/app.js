{
const $ = id => document.getElementById(id);
const on = (el, types, fn) => types.split(' ').forEach(t => el.addEventListener(t, fn, { passive: false }));

// ---- Storage -------------------------------------------------------------------------------
// games: {id, name, title, size, icon, played, blob}; saves and states: raw bytes by game id
let memory = null; // Used when the browser refuses to store anything
const open = new Promise((ok, no) => {
  const r = indexedDB.open('ds-emu', 1);
  r.onupgradeneeded = () => ['games', 'saves', 'states'].forEach(s => r.result.createObjectStore(s));
  r.onsuccess = () => ok(r.result);
  r.onerror = () => no(r.error);
}).catch(() => { memory = { games: new Map, saves: new Map, states: new Map }; return null; });

async function db(store, mode, run) {
  const base = await open;
  return new Promise((ok, no) => {
    const tx = base.transaction(store, mode), req = run(tx.objectStore(store));
    tx.oncomplete = () => ok(req.result);
    tx.onerror = tx.onabort = () => no(tx.error);
  });
}
const get = async (s, k) => { await open; return memory ? memory[s].get(k) : db(s, 'readonly', o => o.get(k)); };
const put = async (s, k, v) => { await open; return memory ? memory[s].set(k, v) : db(s, 'readwrite', o => o.put(v, k)); };
const del = async (s, k) => { await open; return memory ? memory[s].delete(k) : db(s, 'readwrite', o => o.delete(k)); };
const all = async s => { await open; return memory ? [...memory[s].values()] : db(s, 'readonly', o => o.getAll()); };

const pref = (k, fallback) => { try { return JSON.parse(localStorage.getItem('ds-' + k)) ?? fallback; } catch { return fallback; } };
const setPref = (k, v) => { try { localStorage.setItem('ds-' + k, JSON.stringify(v)); } catch {} };

// ---- Small UI helpers ----------------------------------------------------------------------
let toastTimer;
function toast(text) {
  $('toast').textContent = text;
  $('toast').classList.add('on');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => $('toast').classList.remove('on'), 2600);
}

function sheet(title, items) {
  $('sheet-title').textContent = title;
  $('sheet-body').replaceChildren(...items.filter(Boolean).map(item => {
    if (typeof item === 'string') { const p = document.createElement('p'); p.textContent = item; return p; }
    if (item instanceof Node) return item;
    const b = document.createElement('button');
    b.textContent = item.text;
    if (item.danger) b.className = 'danger';
    b.onclick = () => { if (!item.stay) $('sheet').close(); item.run?.(); };
    return b;
  }));
  if (!$('sheet').open) $('sheet').showModal();
}

let picked;
function pickFile(fn) { picked = fn; $('file').value = ''; $('file').click(); }
$('file').onchange = () => { const f = $('file').files[0]; if (f) picked(f); };

async function download(name, bytes) {
  const blob = new Blob([bytes], { type: 'application/octet-stream' });
  try {
    const api = window.claude?.use && await window.claude.use('downloads');
    if (api) await api.save({ filename: name, data: blob });
    else {
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = name;
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 60000);
    }
  } catch { toast('파일을 내보내지 못했어요'); }
}

// ---- Library -------------------------------------------------------------------------------
async function unzip(file) {
  // Take the first game out of a .zip using its central directory
  const tail = new DataView(await file.slice(-65557).arrayBuffer());
  let end = tail.byteLength - 22;
  while (end >= 0 && tail.getUint32(end, true) !== 0x06054b50) end--;
  if (end < 0) return null;
  const at = tail.getUint32(end + 16, true), dir = new DataView(await file.slice(at, at + tail.getUint32(end + 12, true)).arrayBuffer());
  for (let p = 0; p + 46 <= dir.byteLength && dir.getUint32(p, true) === 0x02014b50;) {
    const method = dir.getUint16(p + 10, true), size = dir.getUint32(p + 20, true), n = dir.getUint16(p + 28, true), local = dir.getUint32(p + 42, true);
    const name = new TextDecoder().decode(new Uint8Array(dir.buffer, p + 46, n));
    if (/\.(nds|gba)$/i.test(name)) {
      const h = new DataView(await file.slice(local, local + 30).arrayBuffer());
      const start = local + 30 + h.getUint16(26, true) + h.getUint16(28, true), data = file.slice(start, start + size);
      const blob = method ? await new Response(data.stream().pipeThrough(new DecompressionStream('deflate-raw'))).blob() : data;
      return new File([blob], name.split('/').pop());
    }
    p += 46 + n + dir.getUint16(p + 30, true) + dir.getUint16(p + 32, true);
  }
  return null;
}

async function describe(file) {
  const gba = /\.gba$/i.test(file.name), head = new Uint8Array(await file.slice(0, 0x200).arrayBuffer());
  if (head.length < 0x200) return null;
  const view = new DataView(head.buffer), text = (a, n) => String.fromCharCode(...head.subarray(a, a + n)).replace(/[^ -~]+/g, '').trim();
  const sum = head.reduce((h, b) => Math.imul(h ^ b, 16777619) >>> 0, 2166136261).toString(16);
  const game = { name: gba ? 'game.gba' : 'game.nds', title: file.name.replace(/\.\w+$/, ''), size: file.size, icon: null };
  if (gba) return { ...game, id: `${text(0xAC, 4)}-${sum}` };
  // An NDS header points at both programs, and they must lie inside the file
  if (view.getUint32(0x20, true) >= file.size || view.getUint32(0x30, true) >= file.size || !view.getUint32(0x2C, true)) return null;
  const banner = view.getUint32(0x68, true);
  if (banner && banner + 0x840 <= file.size) {
    const b = new DataView(await file.slice(banner, banner + 0x840).arrayBuffer());
    game.icon = new Uint8ClampedArray(32 * 32 * 4);
    for (let i = 0; i < 1024; i++) {
      const tile = i >> 6, x = (tile & 3) * 8 + (i & 7), y = (tile >> 2) * 8 + ((i >> 3) & 7);
      const c = (b.getUint8(0x20 + (i >> 1)) >> ((i & 1) * 4)) & 15, rgb = b.getUint16(0x220 + c * 2, true);
      game.icon.set([(rgb & 31) * 8.2, ((rgb >> 5) & 31) * 8.2, ((rgb >> 10) & 31) * 8.2, c ? 255 : 0], (y * 32 + x) * 4);
    }
  }
  return { ...game, id: `${text(0xC, 4)}-${sum}` };
}

async function addGame(file) {
  toast('넣는 중…');
  try {
    if (/\.zip$/i.test(file.name)) file = await unzip(file) || file;
    const game = await describe(file);
    if (!game) return toast('DS 게임 파일(.nds)이 아니에요');
    game.blob = file.slice();
    game.played = Date.now();
    try {
      await put('games', game.id, game);
      navigator.storage?.persist?.().catch(() => {});
      toast('게임을 넣었어요');
    } catch {
      return sheet('저장 공간이 부족해요', ['게임을 기기에 저장하지 못했어요. 이번만 파일에서 바로 실행할 수는 있어요.',
        { text: '이번만 실행', run: () => play(game) }, { text: '닫기' }]);
    }
    list();
  } catch { toast('파일을 읽지 못했어요'); }
}

async function list() {
  let games = [];
  try { games = await all('games'); } catch { toast('저장된 게임을 읽지 못했어요'); }
  games.sort((a, b) => b.played - a.played);
  $('empty').hidden = games.length > 0;
  $('games').replaceChildren(...games.map(g => {
    const row = document.createElement('div'), go = document.createElement('button'), more = document.createElement('button');
    const icon = document.createElement('canvas'), text = document.createElement('div'), title = document.createElement('strong'), info = document.createElement('span');
    row.className = 'game'; go.className = 'open';
    icon.width = icon.height = 32;
    if (g.icon) icon.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(g.icon), 32, 32), 0, 0);
    title.textContent = g.title;
    info.textContent = g.size < 1048576 ? '1MB 미만' : `${Math.round(g.size / 1048576)}MB`;
    text.append(title, info);
    go.append(icon, text);
    go.onclick = () => play(g);
    more.textContent = '관리';
    more.onclick = () => manage(g);
    row.append(go, more);
    return row;
  }));
}

async function exportSave(g) {
  const data = await get('saves', g.id);
  data ? download(g.title + '.sav', data) : toast('아직 세이브가 없어요. 게임 안에서 먼저 저장해 주세요');
}

function importSave(g, after) {
  pickFile(async f => {
    let data = new Uint8Array(await f.arrayBuffer());
    // DeSmuME files carry a 122-byte footer
    if (data.length > 122 && new TextDecoder().decode(data.slice(-16)) === '|-DESMUME SAVE-|') data = data.slice(0, -122);
    if (data.length < 512 || data.length > 0x800000 || data.length & (data.length - 1)) return toast('세이브 파일(.sav)이 아닌 것 같아요');
    const old = await get('saves', g.id);
    if (old) await put('saves', g.id + '/backup', old);
    await put('saves', g.id, data);
    toast('세이브를 불러왔어요');
    after?.();
  });
}

function manage(g) {
  sheet(g.title, [
    { text: '세이브 내보내기', run: () => exportSave(g) },
    { text: '세이브 가져오기 (.sav, .dsv)', run: () => importSave(g) },
    { text: '게임 삭제', danger: true, run: () => sheet('게임을 삭제할까요?', ['게임 파일만 지우고 세이브는 남겨 둬요. 같은 파일을 다시 넣으면 이어서 할 수 있어요.',
      { text: '삭제', danger: true, run: async () => { await del('games', g.id); list(); } }, { text: '취소' }]) },
    { text: '닫기' }]);
}
$('add').onclick = () => pickFile(addGame);
on(document, 'dragover', e => e.preventDefault());
on(document, 'drop', e => { e.preventDefault(); if (!game && e.dataTransfer.files[0]) addGame(e.dataTransfer.files[0]); });

// ---- Playing -------------------------------------------------------------------------------
let game, worker, audio, volume, wake, speed = 1, waiting = new Map, nextId = 0, frame, drawing = false;
const contexts = [$('top'), $('bottom')].map(c => c.getContext('2d', { alpha: false }));
const send = (type, data, transfer) => worker?.postMessage({ type, ...data }, transfer || []);
const ask = (type, data, transfer) => new Promise(ok => { waiting.set(++nextId, ok); send(type, { id: nextId, ...data }, transfer); });

async function startAudio(port) {
  // Must begin inside a tap, or iOS keeps it silent
  try { navigator.audioSession.type = 'playback'; } catch {}
  if (!audio) {
    audio = new (window.AudioContext || window.webkitAudioContext)({ latencyHint: 'interactive' });
    audio.resume();
    await audio.audioWorklet.addModule('audio.js');
    volume = audio.createGain();
    volume.gain.value = pref('volume', 1);
    volume.connect(audio.destination);
  }
  audio.resume();
  const node = new AudioWorkletNode(audio, 'player', { numberOfInputs: 0, outputChannelCount: [2] });
  node.connect(volume);
  node.port.postMessage({ port }, [port]);
  return node;
}

let audioNode;
async function play(g) {
  if (game) return;
  game = g;
  frame = null;
  $('home').hidden = true;
  $('play').hidden = false;
  $('stat').textContent = '';
  contexts.forEach(c => c.fillRect(0, 0, 256, 192));
  setSpeed(1);
  const pipe = new MessageChannel();
  const sound = startAudio(pipe.port1).then(n => audioNode = n).catch(() => toast('소리를 켜지 못했어요'));
  try {
    const save = await get('saves', g.id);
    if (save) await put('saves', g.id + '/backup', save);
    if (game !== g) return;
    worker = new Worker('worker.js');
    worker.onmessage = receive;
    worker.onerror = e => crash(e.message || '에뮬레이터를 불러오지 못했어요');
    send('start', { rom: g.blob, name: g.name, save, port: pipe.port2 }, [pipe.port2]);
  } catch (e) { crash(String(e?.message || e)); }
  if (g.blob && !memory) put('games', g.id, { ...g, played: Date.now() }).catch(() => {});
  navigator.wakeLock?.request('screen').then(w => wake = w).catch(() => {});
  await sound;
}

function receive({ data }) {
  if (data.type === 'frame') {
    if (frame) send('recycle', { buf: frame.buf }, [frame.buf]);
    frame = data;
    if (!drawing) { drawing = true; requestAnimationFrame(draw); }
  }
  else if (data.type === 'save') put('saves', game.id, data.data).catch(() => toast('세이브를 기기에 저장하지 못했어요. 메뉴에서 내보내 두세요'));
  else if (data.type === 'reply') { waiting.get(data.id)?.(data.data); waiting.delete(data.id); }
  else if (data.type === 'stats') {
    $('stat').textContent = speed > 1 ? `실제 ${data.speed.toFixed(1)}배` : data.speed < 0.95 ? `${Math.round(data.speed * 100)}% 속도` : '';
    $('stat').title = data.driver ? '음악 분리 재생 지원' : '이 게임은 음악 분리를 지원하지 않아요';
    if (speed > 1 && data.sound === 2 && !game.warned) {
      game.warned = true;
      toast('이 게임은 음악을 따로 재생할 수 없는 방식이라, 배속 중 음악이 끊겨 들려요');
    }
  }
  else if (data.type === 'crash') crash(data.text);
}

function draw() {
  drawing = false;
  if (!frame) return;
  const { buf, gba } = frame;
  frame = null;
  $('play').classList.toggle('gba', !!gba);
  const w = gba ? 240 : 256, h = gba ? 160 : 192, count = gba ? 1 : 2;
  for (let i = 0; i < count; i++) {
    const c = contexts[i].canvas;
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    contexts[i].putImageData(new ImageData(new Uint8ClampedArray(buf, i * w * h * 4, w * h * 4), w, h), 0, 0);
  }
  send('recycle', { buf }, [buf]);
}

function crash(text) {
  stop();
  sheet('게임이 멈췄어요', [text, { text: '확인' }]);
}

function stop() {
  worker?.terminate();
  worker = game = null;
  waiting.clear();
  audioNode?.disconnect();
  wake?.release().catch(() => {});
  wake = null;
  held.clear();
  pointers.clear();
  $('play').hidden = true;
  $('home').hidden = false;
  list();
}

async function leave() {
  const g = game, data = await Promise.race([ask('flush'), new Promise(ok => setTimeout(ok, 1500))]);
  if (g && data) await put('saves', g.id, data).catch(() => {});
  if (game === g) stop();
}

function setSpeed(value) {
  speed = value;
  send('speed', { value });
  document.querySelectorAll('#speeds button').forEach(b => {
    b.classList.toggle('on', +b.dataset.speed === value);
    b.setAttribute('aria-pressed', +b.dataset.speed === value);
  });
  if (value === 1) $('stat').textContent = '';
}
$('speeds').onclick = e => { if (e.target.dataset.speed) setSpeed(+e.target.dataset.speed); };

function layout() {
  $('play').dataset.layout = pref('layout', 'stack');
  $('play').classList.toggle('nopad', !pref('pad', true));
  $('stage').classList.toggle('sharp', pref('sharp', true));
}
layout();

const resume = () => { if (game && !document.hidden) { send('resume'); audio?.resume(); } };
$('sheet').addEventListener('close', resume);
$('exit').onclick = () => { send('pause'); sheet('게임을 나갈까요?', ['게임 안에서 저장하지 않은 진행은 사라져요.', { text: '나가기', danger: true, run: leave }, { text: '계속하기' }]); };

$('menu').onclick = async () => {
  send('pause');
  const g = game, toggle = (text, key, values, now) => ({ text: `${text}: ${values.find(v => v[0] === now)[1]}`, stay: true, run: () => {
    const i = values.findIndex(v => v[0] === now);
    setPref(key, values[(i + 1) % values.length][0]);
    layout();
    $('menu').onclick();
  } });
  const label = document.createElement('label'), range = document.createElement('input');
  Object.assign(range, { type: 'range', id: 'volume', min: 0, max: 1, step: 0.05, value: pref('volume', 1) });
  range.oninput = () => { setPref('volume', +range.value); if (volume) volume.gain.value = +range.value; };
  label.append('음량', range);
  const has = await get('states', g.id).catch(() => null);
  sheet('메뉴', [
    { text: '지금 상태 저장', run: async () => {
      const data = await ask('saveState');
      try { if (!data) throw 0; await put('states', g.id, data); toast('지금 상태를 저장했어요'); } catch { toast('상태를 저장하지 못했어요'); }
    } },
    has && { text: '저장한 상태 불러오기', run: async () => toast(await ask('loadState', { data: has }) ? '불러왔어요' : '저장한 상태를 불러오지 못했어요') },
    label,
    toggle('화면 배치', 'layout', [['stack', '위아래'], ['side', '나란히'], ['touch', '아래 화면 크게']], pref('layout', 'stack')),
    toggle('화면 느낌', 'sharp', [[true, '선명하게'], [false, '부드럽게']], pref('sharp', true)),
    toggle('화면 버튼', 'pad', [[true, '보이기'], [false, '숨기기 (게임패드용)']], pref('pad', true)),
    { text: '세이브 내보내기', run: () => exportSave(g) },
    { text: '계속하기' }]);
};

on(document, 'visibilitychange', () => {
  if (!game) return;
  if (document.hidden) { send('pause'); audio?.suspend(); }
  else if (!$('sheet').open) resume();
});
on(window, 'pagehide', () => send('pause'));

// ---- Input ---------------------------------------------------------------------------------
// Keys: 0 A, 1 B, 2 select, 3 start, 4 right, 5 left, 6 up, 7 down, 8 R, 9 L, 10 X, 11 Y
const held = new Map, pointers = new Map; // key -> set of sources; pointer -> its keys
function hold(source, keys) {
  for (let k = 0; k < 12; k++) {
    const set = held.get(k) || held.set(k, new Set).get(k), was = set.size > 0;
    keys.includes(k) ? set.add(source) : set.delete(source);
    if (was !== set.size > 0) {
      send('key', { key: k, down: set.size > 0 ? 1 : 0 });
      document.querySelector(`.btn[data-key="${k}"]`)?.classList.toggle('down', set.size > 0);
      if (k >= 4 && k < 8) {
        const h = i => held.get(i)?.size > 0;
        $('dpad').style.setProperty('--x', h(4) - h(5));
        $('dpad').style.setProperty('--y', h(7) - h(6));
      }
    }
  }
}

function keysAt(x, y, zone) {
  if (zone === 'dpad') {
    const r = $('dpad').getBoundingClientRect(), dx = (x - r.x) / r.width - .5, dy = (y - r.y) / r.height - .5, d = Math.hypot(dx, dy);
    if (d < .1) return [];
    const keys = [];
    if (dx / d > .42) keys.push(4);
    if (dx / d < -.42) keys.push(5);
    if (dy / d < -.42) keys.push(6);
    if (dy / d > .42) keys.push(7);
    return keys;
  }
  // Buttons can be slid between, as with a thumb on the real thing
  const b = document.elementFromPoint(x, y)?.closest?.('.btn');
  return b ? [+b.dataset.key] : [];
}

on($('play'), 'pointerdown', e => {
  const zone = e.target.closest('#dpad') ? 'dpad' : e.target.closest('.btn') ? 'btn' : null;
  if (!zone) return;
  e.preventDefault();
  try { e.target.releasePointerCapture(e.pointerId); } catch {}
  pointers.set(e.pointerId, zone);
  hold('p' + e.pointerId, keysAt(e.clientX, e.clientY, zone));
});
on(window, 'pointermove', e => { const zone = pointers.get(e.pointerId); if (zone) hold('p' + e.pointerId, keysAt(e.clientX, e.clientY, zone)); });
on(window, 'pointerup pointercancel', e => { if (pointers.delete(e.pointerId)) hold('p' + e.pointerId, []); });
on($('play'), 'touchstart touchmove', e => { if (!e.target.closest('nav')) e.preventDefault(); });
on($('play'), 'contextmenu', e => e.preventDefault());

let pen = null;
const touch = (e, down) => {
  const r = $('bottom').getBoundingClientRect(), at = (v, a, n, m) => Math.max(0, Math.min(m - 1, Math.floor((v - a) / n * m)));
  send('touch', { x: at(e.clientX, r.x, r.width, 256), y: at(e.clientY, r.y, r.height, 192), down });
};
on($('bottom'), 'pointerdown', e => { if (pen !== null) return; e.preventDefault(); pen = e.pointerId; try { $('bottom').setPointerCapture(pen); } catch {} touch(e, 1); });
on($('bottom'), 'pointermove', e => { if (e.pointerId === pen) touch(e, 1); });
on($('bottom'), 'pointerup pointercancel', e => { if (e.pointerId === pen) { pen = null; touch(e, 0); } });

const keymap = { KeyX: 0, KeyZ: 1, ShiftRight: 2, Backspace: 2, Enter: 3, ArrowRight: 4, ArrowLeft: 5, ArrowUp: 6, ArrowDown: 7, KeyW: 8, KeyQ: 9, KeyS: 10, KeyA: 11 };
const down = new Set;
on(window, 'keydown keyup', e => {
  if (!game || $('sheet').open) return;
  if (e.type === 'keydown' && !e.repeat && /^Digit[1-4]$/.test(e.code)) return setSpeed(+e.code.slice(5));
  if (!(e.code in keymap)) return;
  e.preventDefault();
  e.type === 'keydown' ? down.add(keymap[e.code]) : down.delete(keymap[e.code]);
  hold('keyboard', [...down]);
});
on(window, 'blur', () => { down.clear(); hold('keyboard', []); });

const padmap = [1, 0, 11, 10, 9, 8, null, null, 2, 3, null, null, 6, 7, 5, 4];
let trigger = false;
setInterval(() => {
  if (!game || !navigator.getGamepads) return;
  const pad = [...navigator.getGamepads()].find(p => p?.connected);
  if (!pad) return;
  const keys = padmap.filter((k, i) => k !== null && pad.buttons[i]?.pressed), [x = 0, y = 0] = pad.axes;
  if (x > .5) keys.push(4); if (x < -.5) keys.push(5); if (y < -.5) keys.push(6); if (y > .5) keys.push(7);
  hold('gamepad', keys);
  // The right trigger steps through the speeds
  const now = !!pad.buttons[7]?.pressed;
  if (now && !trigger) setSpeed(speed % 4 + 1);
  trigger = now;
}, 8);

// Offline use and home screen install, where the page is hosted on its own
if (window.top === window && location.protocol === 'https:') navigator.serviceWorker?.register('sw.js').catch(() => {});
list();
}
