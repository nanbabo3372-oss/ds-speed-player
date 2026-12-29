{
const $ = id => document.getElementById(id);
const on = (el, types, fn) => types.split(' ').forEach(t => el.addEventListener(t, fn, { passive: false }));

// ---- Storage -------------------------------------------------------------------------------
// games: {id, name, title, size, icon, played, chunks}; older versions had the file itself as "blob"
// roms: the game's bytes as "id/0", "id/1"... Plain bytes, since Safari can lose the file behind a stored Blob
// saves: raw bytes by game id, and "id/meta" {time, synced}, "id/backup" raw bytes
// states: "id/1" to "id/3" {data, time, shot}; older versions kept one state's raw bytes under "id"
let memory = null; // Used when the browser refuses to store anything
const STORES = ['games', 'saves', 'states', 'roms'];
let opened = null;
const open = () => opened ||= new Promise((ok, no) => {
  const r = indexedDB.open('ds-emu', 2);
  r.onupgradeneeded = () => STORES.forEach(s => r.result.objectStoreNames.contains(s) || r.result.createObjectStore(s));
  r.onblocked = () => toast('다른 창에 열려 있는 이 앱을 닫아 주세요', true);
  r.onsuccess = () => {
    r.result.onversionchange = () => r.result.close();
    r.result.onclose = () => opened = null;
    ok(r.result);
  };
  r.onerror = () => no(r.error);
}).catch(() => { memory = Object.fromEntries(STORES.map(s => [s, new Map])); return null; });

async function db(store, mode, run, retried) {
  const base = await open();
  try {
    return await new Promise((ok, no) => {
      const tx = base.transaction(store, mode), req = run(tx.objectStore(store));
      tx.oncomplete = () => ok(req?.result);
      tx.onerror = tx.onabort = () => no(tx.error || new Error('저장소 오류'));
    });
  } catch (error) {
    // Safari can drop the connection while the app is in the background, so connect again once
    if (retried || error?.name === 'QuotaExceededError') throw error;
    opened = null;
    try { base.close(); } catch {}
    return db(store, mode, run, true);
  }
}
const get = async (s, k) => { await open(); return memory ? memory[s].get(k) : db(s, 'readonly', o => o.get(k)); };
const put = async (s, k, v) => { await open(); return memory ? memory[s].set(k, v) : db(s, 'readwrite', o => o.put(v, k)); };
const del = async (s, k) => { await open(); return memory ? memory[s].delete(k) : db(s, 'readwrite', o => o.delete(k)); };
const all = async s => { await open(); return memory ? [...memory[s].values()] : db(s, 'readonly', o => o.getAll()); };

const pref = (k, fallback) => { try { return JSON.parse(localStorage.getItem('ds-' + k)) ?? fallback; } catch { return fallback; } };
const setPref = (k, v) => { try { localStorage.setItem('ds-' + k, JSON.stringify(v)); } catch {} };

const when = time => time ? new Date(time).toLocaleString('ko-KR', { month: 'long', day: 'numeric', hour: 'numeric', minute: '2-digit' }) : '예전에 저장함';
const same = (a, b) => a && b && a.length === b.length && a.every((v, i) => v === b[i]);

// ---- Save backup ---------------------------------------------------------------------------
// Browsers may clear a page's storage, so in-game saves are also kept in the viewer's own private part of
// this artifact's database. A head document names the finished set of parts, so a cut-off upload does no harm.
const heads = new Map, PART = 180000;
let cloud = null, uploading = Promise.resolve();
const saved = new Map; // game id -> its save's meta, or null
const setMeta = (id, meta) => { saved.set(id, meta); return put('saves', id + '/meta', meta); };
const cloudKey = id => id.replace(/[^\w-]/g, '_');
const limit = (promise, ms) => Promise.race([promise, new Promise((_, no) => setTimeout(() => no(new Error('timeout')), ms))]);
const cloudReady = (async () => {
  if (!window.claude?.use) return;
  const [store, user] = await Promise.all([window.claude.use('db'), window.claude.use('user')]);
  const me = store && await user?.id();
  if (!me) return;
  const base = store.doc(`data/users/${me}/saves`), found = await base.collection('heads').get();
  found.docs.forEach(d => heads.set(d.id, d.data()));
  cloud = base;
})().catch(() => {});

const pump = async (bytes, stream) => new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(stream)).arrayBuffer());

async function cloudLoad(id) {
  const key = cloudKey(id), head = heads.get(key);
  const parts = await limit(Promise.all(Array.from({ length: head.parts }, (_, i) => cloud.collection('parts').doc(`${key}-${head.set}${i}`).get())), 15000);
  const text = atob(parts.map(p => p.data().text).join(''));
  const data = await pump(Uint8Array.from(text, c => c.charCodeAt(0)), new DecompressionStream('gzip'));
  if (data.length !== head.size) throw new Error('size');
  await put('saves', id, data);
  await setMeta(id, { time: head.time, synced: head.time });
  return data;
}

// Uploads run one after another. "force" is for when the player chose this device's save over the other one.
const cloudStore = (id, force) => uploading = uploading.then(async () => {
  await cloudReady;
  const data = await get('saves', id), meta = await get('saves', id + '/meta');
  if (!cloud || !data || !meta || meta.time === meta.synced) return;
  const key = cloudKey(id), ref = cloud.collection('heads').doc(key), now = await limit(ref.get(), 15000), old = now.data();
  if (old) heads.set(key, old);
  if (!force && old && old.time !== meta.synced) return; // Another device saved since: ask when the game is opened
  const zip = await pump(data, new CompressionStream('gzip'));
  let text = '';
  for (let i = 0; i < zip.length; i += 0x8000) text += String.fromCharCode(...zip.subarray(i, i + 0x8000));
  text = btoa(text);
  const head = { time: meta.time, size: data.length, parts: Math.ceil(text.length / PART), set: old?.set === 'a' ? 'b' : 'a' };
  for (let i = 0; i < head.parts; i++) await limit(cloud.collection('parts').doc(`${key}-${head.set}${i}`).set({ text: text.slice(i * PART, (i + 1) * PART) }), 20000);
  await limit(ref.set(head), 15000);
  heads.set(key, head);
  const latest = await get('saves', id + '/meta');
  await setMeta(id, { ...latest, synced: head.time });
}).catch(() => {}); // It is tried again at the next save or the next visit

async function storeSave(id, data) {
  const meta = await get('saves', id + '/meta');
  await put('saves', id, data);
  await setMeta(id, { time: Date.now(), synced: meta?.synced || 0 });
}

// ---- Small UI helpers ----------------------------------------------------------------------
let toastTimer;
function toast(text, stay) {
  $('toast').textContent = text;
  $('toast').classList.add('on');
  clearTimeout(toastTimer);
  if (!stay) toastTimer = setTimeout(() => $('toast').classList.remove('on'), 2600);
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

$('files').onchange = () => addGames([...$('files').files], false);
$('dir').onchange = () => addGames([...$('dir').files].filter(f => /\.(nds|gba|zip)$/i.test(f.name) && f.name[0] !== '.'), true);

function segment(root, key, value, pick) {
  root.querySelectorAll('button').forEach(b => {
    b.classList.toggle('on', b.dataset[key] === value);
    b.setAttribute('aria-pressed', b.dataset[key] === value);
    b.onclick = () => pick(b.dataset[key]);
  });
}

const system = matchMedia('(prefers-color-scheme: dark)');
function skin() {
  const root = document.documentElement, chosen = pref('skin', null);
  if (chosen) root.dataset.skin = chosen;
  const now = chosen || (root.dataset.theme ? (root.dataset.theme === 'dark' ? 'black' : 'white') : system.matches ? 'black' : 'white');
  document.querySelectorAll('.themes').forEach(el => segment(el, 'skin', now, v => { setPref('skin', v); skin(); }));
}
system.addEventListener('change', skin);
const themeWatch = new MutationObserver(skin);
themeWatch.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });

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

const CHUNK = 8 << 20;
async function storeRom(id, file) {
  const chunks = Math.ceil(file.size / CHUNK);
  try {
    for (let i = 0; i < chunks; i++) await put('roms', `${id}/${i}`, await file.slice(i * CHUNK, (i + 1) * CHUNK).arrayBuffer());
  } catch (error) { await dropRom(id, chunks); throw error; }
  return chunks;
}
async function dropRom(id, chunks) { for (let i = 0; i < chunks; i++) await del('roms', `${id}/${i}`).catch(() => {}); }

// The whole game goes into memory, so nothing has to be read from storage while playing
async function loadRom(g) {
  if (!g.chunks) return new Uint8Array(await g.blob.arrayBuffer());
  const data = new Uint8Array(g.size);
  for (let i = 0; i < g.chunks; i++) {
    const part = await get('roms', `${g.id}/${i}`);
    if (!part) throw new Error('missing');
    data.set(new Uint8Array(part), i * CHUNK);
  }
  return data;
}

async function describe(file) {
  const gba = /\.gba$/i.test(file.name), head = new Uint8Array(await file.slice(0, 0x200).arrayBuffer());
  if (head.length < 0x200) return null;
  const view = new DataView(head.buffer), text = (a, n) => String.fromCharCode(...head.subarray(a, a + n)).replace(/[^ -~]+/g, '').trim();
  const sum = head.reduce((h, b) => Math.imul(h ^ b, 16777619) >>> 0, 2166136261).toString(16);
  const game = { name: gba ? 'game.gba' : 'game.nds', title: file.name.replace(/\.\w+$/, ''), size: file.size, icon: null };
  if (gba && head[0xB2] !== 0x96) return null; // Every GBA header has this byte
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

async function addGames(files, folder) {
  if (!files.length) return folder && toast('폴더에 .nds나 .gba 파일이 없어요');
  const have = new Set((await all('games').catch(() => [])).filter(g => g.chunks).map(g => g.id));
  let added = 0, known = 0, bad = 0, full = null;
  for (const [i, original] of files.entries()) {
    toast(files.length > 1 ? `넣는 중… ${i + 1}/${files.length}` : '넣는 중…', true);
    try {
      let file = original;
      if (/\.zip$/i.test(file.name)) file = await unzip(file) || file;
      const game = await describe(file);
      if (!game) { bad++; continue; }
      if (have.has(game.id) && files.length > 1) { known++; continue; }
      game.played = Date.now();
      try { await file.slice(0, 1).arrayBuffer(); } catch { bad++; continue; }
      try { game.chunks = await storeRom(game.id, file); await put('games', game.id, game); }
      catch (error) {
        if (error?.name === 'NotFoundError' || error?.name === 'NotReadableError') { bad++; continue; }
        full = { ...game, chunks: 0, blob: file };
        break;
      }
      have.add(game.id);
      added++;
    } catch { bad++; }
  }
  navigator.storage?.persist?.().catch(() => {});
  await list();
  toast([added && `게임 ${added}개를 넣었어요`, known && `${known}개는 이미 있어요`, bad && `${bad}개는 게임 파일이 아니거나 읽지 못했어요`].filter(Boolean).join(', ') || '넣은 게임이 없어요');
  if (full) sheet('저장 공간이 부족해요', [`'${full.title}'부터는 기기에 저장하지 못했어요. 이번만 파일에서 바로 실행할 수는 있어요.`,
    { text: '이번만 실행', run: () => play(full) }, { text: '닫기' }]);
}

const isGba = g => /\.gba$/.test(g.name);
async function list() {
  let games = [];
  try { games = await all('games'); } catch { toast('저장된 게임을 읽지 못했어요'); }
  for (const g of games) {
    let meta = await get('saves', g.id + '/meta').catch(() => null);
    if (!meta && await get('saves', g.id).catch(() => null)) {
      meta = { time: g.played, synced: 0 }; // From before saves had dates
      await setMeta(g.id, meta).catch(() => {});
    }
    saved.set(g.id, meta || null);
  }
  games.sort((a, b) => b.played - a.played);
  $('empty').hidden = games.length > 0;
  $('search').hidden = games.length < 7;
  $('games').replaceChildren(...games.map(g => {
    const row = document.createElement('div'), go = document.createElement('button'), more = document.createElement('button');
    const icon = document.createElement('canvas'), text = document.createElement('div'), title = document.createElement('strong'), info = document.createElement('span');
    row.className = 'game'; go.className = 'open';
    row.dataset.name = g.title.toLowerCase();
    icon.width = icon.height = 32;
    const x = icon.getContext('2d');
    if (g.icon) x.putImageData(new ImageData(new Uint8ClampedArray(g.icon), 32, 32), 0, 0);
    title.textContent = g.title;
    const time = saved.get(g.id)?.time || heads.get(cloudKey(g.id))?.time;
    info.textContent = time ? `저장 기록 ${when(time)}` : '저장 기록 없음';
    if (isGba(g)) icon.className = 'none';
    text.append(title, info);
    if (isGba(g)) { const tag = document.createElement('b'); tag.className = 'tag'; tag.textContent = 'GBA'; go.append(tag); }
    go.append(icon, text);
    go.onclick = () => choose(g);
    more.textContent = '관리';
    more.onclick = () => manage(g);
    row.append(go, more);
    return row;
  }));
  find();
}
const find = () => { const q = $('search').hidden ? '' : $('search').value.trim().toLowerCase(); document.querySelectorAll('.game').forEach(r => r.hidden = !r.dataset.name.includes(q)); };
$('search').oninput = find;

// Open a game, asking first if this device and the backup both have progress the other lacks
function choose(g) {
  const meta = saved.get(g.id), head = heads.get(cloudKey(g.id));
  if (!meta || !head || head.time === meta.synced) return play(g);
  if (meta.time === meta.synced) return play(g, true);
  sheet('저장 기록이 두 개예요', ['다른 곳에서 저장한 기록이 이 기기의 기록과 달라요. 어느 쪽으로 이어서 할까요? 고르지 않은 기록은 지워져요.',
    { text: `이 기기 (${when(meta.time)})`, run: () => { play(g); cloudStore(g.id, true); } },
    { text: `백업된 기록 (${when(head.time)})`, run: () => play(g, true) }, { text: '취소' }]);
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
    await storeSave(g.id, data);
    cloudStore(g.id);
    list();
    toast('세이브를 불러왔어요');
    after?.();
  });
}

// ---- Patches -------------------------------------------------------------------------------
const crcTable = Uint32Array.from({ length: 256 }, (_, n) => { for (let i = 0; i < 8; i++) n = n & 1 ? n >>> 1 ^ 0xEDB88320 : n >>> 1; return n; });
function crc32(data) { let c = ~0; for (let i = 0; i < data.length; i++) c = crcTable[(c ^ data[i]) & 255] ^ c >>> 8; return ~c >>> 0; }
class PatchError extends Error {}
const wrongGame = '이 게임에 맞는 패치가 아니에요';

function applyPatch(rom, patch) {
  const broken = () => { throw new PatchError('패치 파일이 깨졌어요'); };
  const magic = String.fromCharCode(...patch.subarray(0, 5));
  let p = 0;
  const byte = () => p < patch.length ? patch[p++] : broken();
  if (magic === 'PATCH') { // IPS has no checksums, so a wrong game can't be noticed
    p = 5;
    const big = n => { let v = 0; while (n--) v = v * 256 + byte(); return v; };
    const parts = [];
    let size = rom.length, cut = 0;
    for (let at; (at = big(3)) !== 0x454F46;) {
      const n = big(2), run = n ? 0 : big(2), start = p;
      if (n) { p += n; if (p > patch.length) broken(); }
      parts.push(n ? [at, patch.subarray(start, p)] : [at, null, run, byte()]);
      size = Math.max(size, at + (n || run));
    }
    if (patch.length - p === 3) cut = big(3);
    const out = new Uint8Array(size);
    out.set(rom);
    for (const [at, data, run, value] of parts) data ? out.set(data, at) : out.fill(value, at, at + run);
    return cut ? out.slice(0, cut) : out;
  }
  if (magic.slice(0, 4) !== 'BPS1' || patch.length < 19) throw new PatchError('.bps나 .ips 패치 파일이 아니에요');
  const view = new DataView(patch.buffer, patch.byteOffset, patch.length), end = patch.length - 12;
  if (view.getUint32(end + 8, true) !== crc32(patch.subarray(0, end + 8))) broken();
  const number = () => { let v = 0, scale = 1; for (;;) { const b = byte(); v += (b & 127) * scale; if (b & 128) return v; scale *= 128; v += scale; } };
  p = 4;
  const from = number(), size = number(), notes = number();
  p += notes;
  if (from !== rom.length || view.getUint32(end, true) !== crc32(rom)) throw new PatchError(wrongGame);
  if (size > 0x20000000) broken();
  const out = new Uint8Array(size);
  let at = 0, source = 0, target = 0;
  while (p < end) {
    const v = number(), kind = v % 4, n = Math.floor(v / 4) + 1;
    if (at + n > size) broken();
    if (kind === 0) out.set(rom.subarray(at, at + n), at);
    else if (kind === 1) { out.set(patch.subarray(p, p + n), at); p += n; }
    else {
      const move = number(), by = (move % 2 ? -1 : 1) * Math.floor(move / 2);
      if (kind === 2) { source += by; if (source < 0 || source + n > rom.length) broken(); out.set(rom.subarray(source, source + n), at); source += n; }
      else { target += by; if (target < 0 || target >= at) broken(); for (let i = 0; i < n; i++) out[at + i] = out[target++]; }
    }
    at += n;
  }
  if (at !== size || view.getUint32(end + 4, true) !== crc32(out)) broken();
  return out;
}

// The patched game is a new entry with a copy of the save, so the original stays as it is
function patchGame(g) {
  pickFile(async f => {
    toast('패치하는 중…', true);
    try {
      // A newer patch on a patched game starts over from the original, and goes on with this game's save
      const patch = new Uint8Array(await f.arrayBuffer()), first = g.id.replace(/-p[0-9a-f]{1,8}$/, '');
      const base = first === g.id ? g : await get('games', first), id = `${first}-p${crc32(patch.subarray(0, -4)).toString(16)}`; // A BPS file ends in its own checksum, which would make every number the same
      if (!base) throw new PatchError('원본 게임이 목록에 있어야 해요. 원본을 다시 넣어 주세요');
      if ((await get('games', id))?.chunks) return toast('이 패치를 적용한 게임이 이미 있어요');
      const rom = await loadRom(base).catch(() => { throw new PatchError('게임 파일을 읽지 못했어요'); });
      const out = applyPatch(rom, patch);
      const made = { ...base, id, title: `${base.title} (${f.name.replace(/\.\w+$/, '')})`, size: out.length, played: Date.now() };
      delete made.blob;
      const save = await get('saves', g.id), had = await get('saves', id);
      made.chunks = await storeRom(id, new Blob([out]));
      if (save && !had) await storeSave(id, save);
      await put('games', id, made);
      await list();
      toast(had ? '패치한 게임을 다시 넣었어요. 예전 세이브로 이어져요' : save ? '패치한 게임을 만들고 세이브도 복사했어요' : '패치한 게임을 만들었어요');
    } catch (error) {
      toast(error instanceof PatchError ? error.message : error?.name === 'QuotaExceededError' ? '저장 공간이 부족해요' : '패치하지 못했어요');
    }
  });
}

function manage(g) {
  sheet(g.title, [
    { text: '치트', stay: true, run: () => showCheats(g) },
    { text: '세이브 내보내기', run: () => exportSave(g) },
    { text: '세이브 가져오기 (.sav, .dsv)', run: () => importSave(g) },
    { text: '패치 적용 (.bps, .ips)', run: () => patchGame(g) },
    { text: '게임 삭제', danger: true, run: () => sheet('게임을 삭제할까요?', ['게임 파일만 지우고 세이브는 남겨 둬요. 같은 파일을 다시 넣으면 이어서 할 수 있어요.',
      { text: '삭제', danger: true, run: async () => { await del('games', g.id); await dropRom(g.id, g.chunks || 0); list(); } }, { text: '취소' }]) },
    { text: '닫기' }]);
}
$('add').onclick = () => { $('files').value = ''; $('files').click(); };
$('folder').onclick = () => { $('dir').value = ''; $('dir').click(); };
$('folder').hidden = !('webkitdirectory' in HTMLInputElement.prototype);
on(document, 'dragover', e => e.preventDefault());
on(document, 'drop', e => { e.preventDefault(); if (!game && e.dataTransfer.files[0]) addGames([...e.dataTransfer.files], false); });

// ---- Playing -------------------------------------------------------------------------------
let game, worker, audio, volume, wake, speed = 1, waiting = new Map, nextId = 0, frame, drawing = false;
const contexts = [$('top'), $('bottom')].map(c => c.getContext('2d', { alpha: false }));
const send = (type, data, transfer) => worker?.postMessage({ type, ...data }, transfer || []);
const ask = (type, data, transfer) => new Promise(ok => { waiting.set(++nextId, ok); send(type, { id: nextId, ...data }, transfer); });

let meter, keeper;
// iOS mutes web audio in silent mode, but not while the page also plays a media file.
// So a silent one repeats during games. Like the rest, it must begin inside a tap.
function keepSound() {
  if (!keeper) {
    keeper = new Audio(toneFile(0));
    keeper.loop = keeper.playsInline = true;
  }
  if (keeper.paused) keeper.play().catch(() => {});
}

async function startAudio(port) {
  // Must begin inside a tap, or iOS keeps it silent
  try { navigator.audioSession.type = 'playback'; } catch {}
  keepSound();
  if (!audio) {
    audio = new (window.AudioContext || window.webkitAudioContext)({ latencyHint: 'interactive' });
    audio.resume();
    const made = audio;
    try { await made.audioWorklet.addModule('audio.js'); }
    catch (e) { if (audio === made) audio = null; made.close().catch(() => {}); throw e; }
    if (audio !== made) throw new Error('replaced');
    volume = audio.createGain();
    volume.gain.value = pref('volume', 1);
    meter = audio.createAnalyser();
    volume.connect(meter);
    volume.connect(audio.destination);
  }
  audio.resume();
  const node = new AudioWorkletNode(audio, 'player', { numberOfInputs: 0, outputChannelCount: [2] });
  node.connect(volume);
  node.port.postMessage({ port }, [port]);
  return node;
}

let audioNode, healing = 0;
// iOS can stop the sound for good after a call, a video or another app, sometimes while still
// claiming to play. A tap may turn it back on, so check on each one, and start over if that fails.
function healAudio() {
  if (!game || !worker || document.hidden || editing || $('sheet').open || Date.now() - healing < 2000) return;
  healing = Date.now();
  if (audio && audio.state !== 'running') audio.resume().catch(() => {});
  keepSound();
  const checked = audio, time = audio?.currentTime;
  setTimeout(() => {
    if (checked && (audio !== checked || checked.currentTime !== time) || !game || document.hidden) return;
    broken = true;
  }, 700);
  if (!broken) return;
  broken = false;
  audioNode?.disconnect();
  audio?.close().catch(() => {});
  audio = null;
  const pipe = new MessageChannel();
  send('audio', { port: pipe.port2 }, [pipe.port2]);
  startAudio(pipe.port1).then(n => audioNode = n).catch(() => { broken = true; });
}
let broken = false;
for (const type of ['touchend', 'click', 'keydown']) on(document, type, healAudio, { capture: true, passive: true });
async function play(g, fromCloud) {
  if (game) return;
  game = g;
  frame = null;
  $('home').hidden = true;
  $('play').hidden = false;
  $('play').classList.toggle('gba', isGba(g));
  layout();
  $('stat').textContent = '';
  contexts.forEach(c => c.fillRect(0, 0, 256, 192));
  setSpeed(1);
  const pipe = new MessageChannel();
  const sound = startAudio(pipe.port1).then(n => audioNode = n).catch(() => toast('소리를 켜지 못했어요'));
  try {
    let save = await get('saves', g.id);
    if (save) await put('saves', g.id + '/backup', save);
    if (!save && !heads.size) await limit(cloudReady, 5000).catch(() => {});
    if ((fromCloud || !save) && heads.has(cloudKey(g.id))) {
      try { save = await cloudLoad(g.id); }
      catch {
        if (game !== g) return;
        stop();
        return sheet('저장 기록을 불러오지 못했어요', ['백업된 저장 기록이 있는데 지금은 받아오지 못했어요. 인터넷 연결을 확인하고 다시 해 주세요.', { text: '다시 하기', run: () => play(g, fromCloud) }, { text: '닫기' }]);
      }
    }
    if (game !== g) return;
    let rom;
    try {
      rom = await loadRom(g);
      if (!g.chunks && saved.has(g.id)) { // Stored by an older version
        g.chunks = await storeRom(g.id, new Blob([rom])).catch(() => 0);
        if (g.chunks) delete g.blob;
      }
    } catch (error) {
      if (game !== g) return;
      stop();
      if (error instanceof RangeError) return sheet('메모리가 부족해요', ['다른 앱이나 사파리 탭을 닫고 다시 켜 주세요.', { text: '확인' }]);
      return sheet('게임 파일을 다시 골라 주세요', ['사파리가 저장해 둔 게임 파일을 잃어버렸어요. 같은 파일을 다시 넣으면 세이브와 상태 저장은 그대로 이어져요.',
        { text: '파일 고르기', run: () => $('add').click() }, { text: '닫기' }]);
    }
    const cheats = cheatText(await get('states', g.id + '/cheats').catch(() => null) || []);
    if (game !== g) return;
    worker = new Worker('worker.js?v=6');
    worker.onmessage = e => { if (game === g) receive(e); };
    worker.onerror = e => crash(e.message || '에뮬레이터를 불러오지 못했어요');
    send('start', { rom, name: g.name, save, port: pipe.port2, cheats }, [pipe.port2, rom.buffer]);
  } catch (e) { crash(String(e?.message || e)); }
  if (g.chunks && worker) put('games', g.id, { ...g, played: Date.now() }).catch(() => {});
  navigator.wakeLock?.request('screen').then(w => wake = w).catch(() => {});
  await sound;
}

function receive({ data }) {
  if (data.type === 'frame') {
    if (frame) send('recycle', { buf: frame.buf }, [frame.buf]);
    frame = data;
    if (!drawing) { drawing = true; requestAnimationFrame(draw); }
  }
  else if (data.type === 'save') keepSave(game.id, data.data);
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

// A game writes its save bit by bit, so report and back it up once it has been quiet for a moment
let saveTimer, saving = Promise.resolve();
function keepSave(id, data) {
  saving = saving.then(() => storeSave(id, data)).then(() => {
    clearTimeout(saveTimer);
    saveTimer = setTimeout(() => { toast('게임 저장 기록을 보관했어요'); cloudStore(id); }, 2000);
  }).catch(() => toast('세이브를 기기에 저장하지 못했어요. 메뉴에서 내보내 두세요'));
}

function draw() {
  drawing = false;
  if (!frame) return;
  const { buf, gba } = frame;
  frame = null;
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
  keeper?.pause();
  wake?.release().catch(() => {});
  wake = null;
  held.clear();
  pointers.clear();
  if (editing) endEdit();
  $('play').hidden = true;
  $('home').hidden = false;
  list();
}

async function leave() {
  const g = game, data = await Promise.race([ask('flush'), new Promise(ok => setTimeout(ok, 1500))]);
  await saving;
  if (g && data && !same(data, await get('saves', g.id).catch(() => null))) await storeSave(g.id, data).catch(() => {});
  if (g) cloudStore(g.id);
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
  $('play').classList.toggle('joy', pref('stick', 'cross') === 'joy');
  $('stage').classList.toggle('sharp', pref('sharp', true));
  arrange();
}

const resume = () => { if (game && !document.hidden && !editing && !$('sheet').open) { send('resume'); audio?.resume(); keepSound(); } };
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
  const themes = document.querySelector('.themes').cloneNode(true);
  sheet('메뉴', [
    label,
    themes,
    { text: '치트', stay: true, run: () => showCheats(g) },
    { text: '버튼 위치 바꾸기', run: startEdit },
    !isGba(g) && toggle('화면 배치', 'layout', [['stack', '위아래'], ['side', '나란히'], ['touch', '아래 화면 크게']], pref('layout', 'stack')),
    toggle('화면 느낌', 'sharp', [[true, '선명하게'], [false, '부드럽게']], pref('sharp', true)),
    toggle('화면 버튼', 'pad', [[true, '보이기'], [false, '숨기기 (게임패드용)']], pref('pad', true)),
    { text: '소리 점검', stay: true, run: checkSound },
    { text: '세이브 내보내기', run: () => exportSave(g) },
    { text: '계속하기' }]);
  skin();
};

// ---- Cheats: kept for each game, and checked by the emulator ----
const cheatText = cheats => cheats.map(c => (c.on ? '+' : '-') + '\n' + c.code + '\n').join('');
const saveCheats = (g, cheats) => put('states', g.id + '/cheats', cheats);
// Use a list right away; returns which line of each cheat can't be used, or 0
const useCheats = async cheats => worker ? await ask('cheats', { text: cheatText(cheats) }) || [] : [];

async function showCheats(g) {
  const cheats = await get('states', g.id + '/cheats') || [];
  if (worker && game !== g) return;
  const rows = cheats.map((cheat, i) => {
    const row = document.createElement('div'), label = document.createElement('label'), box = document.createElement('input'), name = document.createElement('span');
    row.className = 'cheat';
    Object.assign(box, { type: 'checkbox', checked: cheat.on });
    name.textContent = cheat.name;
    label.append(box, name);
    row.append(label);
    box.onchange = async () => {
      cheat.on = box.checked;
      try { await saveCheats(g, cheats); } catch { toast('저장하지 못했어요'); }
      useCheats(cheats);
    };
    const button = document.createElement('button');
    button.textContent = worker ? '수정' : '삭제';
    button.setAttribute('aria-label', `${cheat.name} ${button.textContent}`);
    button.onclick = () => worker ? editCheat(g, cheats, i) : removeCheat(g, cheats, i);
    row.append(button);
    return row;
  });
  sheet('치트', [
    cheats.length ? '치트를 켜기 전에 게임을 저장해 두세요. 게임 버전에 안 맞는 코드는 게임을 멈추게 할 수 있어요.' : '아직 추가한 치트가 없어요.',
    ...rows,
    worker ? { text: '치트 추가', stay: true, run: () => editCheat(g, cheats, cheats.length) } : '치트 추가와 수정은 게임을 켠 뒤 메뉴에서 할 수 있어요.',
    { text: '뒤로', stay: true, run: () => worker ? $('menu').onclick() : manage(g) }]);
}

async function removeCheat(g, cheats, i) {
  cheats.splice(i, 1);
  try { await saveCheats(g, cheats); } catch { toast('저장하지 못했어요'); }
  await useCheats(cheats);
  showCheats(g);
}

function editCheat(g, cheats, i) {
  const old = cheats[i], name = document.createElement('input'), code = document.createElement('textarea'), error = document.createElement('p');
  Object.assign(name, { type: 'text', placeholder: '이름 (예: 돈 최대)', value: old?.name || '', maxLength: 60, autocomplete: 'off' });
  Object.assign(code, { value: old?.code || '', spellcheck: false, autocomplete: 'off', autocapitalize: 'characters',
    placeholder: isGba(g) ? '82025840 0044' : '94000130 FCFF0000\n02123456 0000270F\nD2000000 00000000' });
  name.setAttribute('aria-label', '치트 이름');
  code.setAttribute('aria-label', '치트 코드');
  code.setAttribute('autocorrect', 'off');
  error.className = 'error';
  error.setAttribute('role', 'alert');
  // Several at once: each starts with its name in brackets. They start off, and replace ones with the same name.
  const many = async text => {
    const next = [...cheats], added = [];
    for (const part of text.split(/^(?=\[.+\]$)/m)) {
      const [, title, body] = part.match(/^\[(.+)\]\n?([^]*)$/) || [];
      if (!title) return error.textContent = '첫 줄에 [이름]을 넣어 주세요.';
      const cheat = { name: title.trim().slice(0, 60), code: body.trim(), on: false }, at = next.findIndex(c => c.name === cheat.name);
      at < 0 ? next.push(cheat) : next[at] = cheat;
      added.push(cheat);
    }
    const result = await useCheats(next), wrong = added.find(c => result[next.indexOf(c)]);
    if (wrong) {
      useCheats(cheats);
      return error.textContent = `'${wrong.name}'의 ${result[next.indexOf(wrong)]}번째 줄은 쓸 수 없는 코드예요.`;
    }
    try { await saveCheats(g, next); } catch { toast('저장하지 못했어요'); }
    showCheats(g);
    toast(`${added.length}개를 넣었어요. 쓸 것만 켜세요`);
  };
  const save = async () => {
    const text = code.value.normalize('NFKC').split('\n').map(line => line.trim()).join('\n').trim();
    const blank = text.split('\n').findIndex(line => /^[\dA-F\s:]*[XYZ?]{2,}[\dA-FXYZ\s:?]*$/i.test(line)) + 1;
    if (!text) return error.textContent = '코드를 넣어 주세요.';
    if (blank) return error.textContent = `${blank}번째 줄의 X나 Y 자리에는 원하는 값을 넣어 주세요. 코드를 찾은 곳에 값 목록이 있을 거예요.`;
    if (!old && /^\[.+\]$/m.test(text)) return many(text);
    const next = [...cheats];
    next[i] = { name: name.value.trim() || `치트 ${i + 1}`, code: text, on: old ? old.on : true };
    const bad = (await useCheats(next))[i];
    if (bad) {
      useCheats(cheats);
      return error.textContent = `${bad}번째 줄은 쓸 수 없는 코드예요. ` + (isGba(g) ? '코드브레이커, 게임샤크, 액션 리플레이 코드만 돼요.' : 'DS 액션 리플레이 코드만 돼요.');
    }
    try { await saveCheats(g, next); } catch { toast('저장하지 못했어요'); }
    showCheats(g);
  };
  sheet(old ? '치트 수정' : '치트 추가', [
    (isGba(g) ? '코드브레이커, 게임샤크, 액션 리플레이 코드를 그대로 붙여 넣으세요.' : 'DS 액션 리플레이 코드를 그대로 붙여 넣으세요.') + ' 마스터 코드가 따로 있으면 먼저 추가하세요.' + (old ? '' : ' [이름] 줄로 나누면 여러 개를 한 번에 넣을 수 있어요.'),
    name, code, error,
    { text: '저장', stay: true, run: save },
    old && { text: '삭제', danger: true, stay: true, run: () => removeCheat(g, cheats, i) },
    { text: '취소', stay: true, run: () => showCheats(g) }]);
}

// ---- Sound check: plays a test tone both ways, so it's clear which one the device lets through ----
function toneFile(loudness) {
  // One second at 440Hz as a WAV file
  const n = 22050, view = new DataView(new ArrayBuffer(44 + n * 2));
  const text = (at, t) => [...t].forEach((c, i) => view.setUint8(at + i, c.charCodeAt(0)));
  text(0, 'RIFF'); view.setUint32(4, 36 + n * 2, true); text(8, 'WAVEfmt '); view.setUint32(16, 16, true);
  view.setUint16(20, 1, true); view.setUint16(22, 1, true); view.setUint32(24, n, true); view.setUint32(28, n * 2, true);
  view.setUint16(32, 2, true); view.setUint16(34, 16, true); text(36, 'data'); view.setUint32(40, n * 2, true);
  for (let i = 0; i < n; i++) view.setInt16(44 + i * 2, Math.sin(i / n * 440 * 2 * Math.PI) * loudness * Math.min(1, i / 500, (n - i) / 500), true);
  return URL.createObjectURL(new Blob([view.buffer], { type: 'audio/wav' }));
}

function checkSound() {
  const info = document.createElement('p'), g = game;
  sheet('소리 점검', [
    '차례로 눌러서 "삐" 소리가 들리는지 확인해 보세요.',
    { text: '1번 소리 듣기', stay: true, run: () => {
      if (!audio) return toast('1번 소리를 켤 수 없어요');
      audio.resume().catch(() => {});
      const tone = audio.createOscillator(), level = audio.createGain();
      level.gain.value = 0.25;
      tone.connect(level).connect(audio.destination);
      tone.start();
      tone.stop(audio.currentTime + 1);
    } },
    { text: '2번 소리 듣기', stay: true, run: () => {
      const url = toneFile(9000), tone = new Audio(url);
      tone.onended = () => URL.revokeObjectURL(url);
      tone.play().catch(e => toast('2번 소리를 켤 수 없어요: ' + e.name));
    } },
    info,
    { text: '닫기' }]);
  const show = async () => {
    const before = audio?.currentTime;
    await new Promise(ok => setTimeout(ok, 500));
    if (!info.isConnected || !$('sheet').open || game !== g) return;
    info.textContent = `상태: ${audio ? audio.state : '없음'} · ${audio && audio.currentTime > before ? '재생 중' : '멈춤'} · ${audioNode ? '연결됨' : '연결 안 됨'} · 게임 소리 ${Math.round(loudest * 100)} · 음량 ${Math.round(pref('volume', 1) * 100)} · 보조 ${keeper && !keeper.paused ? '켜짐' : '꺼짐'}`;
    show();
  };
  show();
}
let loudest = 0; // Of what the game has played recently
setInterval(() => {
  if (!game || !meter || $('sheet').open) return;
  const wave = new Float32Array(meter.fftSize);
  meter.getFloatTimeDomainData(wave);
  loudest = wave.reduce((most, v) => Math.max(most, Math.abs(v)), loudest * 0.95);
}, 250);

// ---- Save states: three slots per game -----------------------------------------------------
function picture() {
  const c = document.createElement('canvas'), gba = $('play').classList.contains('gba');
  c.width = 192; c.height = 288;
  const x = c.getContext('2d');
  x.fillRect(0, 0, 192, 288);
  if (gba) x.drawImage($('top'), 0, 80, 192, 128);
  else { x.drawImage($('top'), 0, 0, 192, 144); x.drawImage($('bottom'), 0, 144, 192, 144); }
  return c.toDataURL('image/jpeg', .8);
}

$('states').onclick = async () => {
  send('pause');
  const g = game, old = await get('states', g.id).catch(() => null);
  if (old) { // Move the single state of older versions into the first slot
    try { if (!await get('states', g.id + '/1')) await put('states', g.id + '/1', { data: old, time: 0, shot: null }); await del('states', g.id); } catch {}
  }
  const slots = await Promise.all([1, 2, 3].map(n => get('states', `${g.id}/${n}`).catch(() => null)));
  if (game !== g) return;
  const back = { text: '취소', stay: true, run: () => $('states').onclick() };
  const save = async n => {
    const shot = picture(), data = await ask('saveState');
    try { if (!data) throw 0; await put('states', `${g.id}/${n}`, { data, time: Date.now(), shot }); toast(`${n}번 칸에 저장했어요`); }
    catch { toast('상태를 저장하지 못했어요. 저장 공간을 확인해 주세요'); }
  };
  sheet('상태 저장', [...slots.map((slot, i) => {
    const n = i + 1, row = document.createElement('div'), pic = document.createElement(slot?.shot ? 'img' : 'i'), side = document.createElement('div');
    const name = document.createElement('strong'), time = document.createElement('span'), buttons = document.createElement('div');
    row.className = 'slot';
    if (slot?.shot) { pic.src = slot.shot; pic.alt = ''; }
    name.textContent = `${n}번 칸`;
    time.textContent = slot ? when(slot.time) : '비어 있음';
    const button = (text, run, cls) => { const b = document.createElement('button'); b.textContent = text; b.className = cls || ''; b.onclick = run; buttons.append(b); };
    if (slot) button('불러오기', () => sheet(`${n}번 칸을 불러올까요?`, ['지금 진행하던 곳은 사라지고, 저장한 순간으로 돌아가요.',
      { text: '불러오기', run: async () => toast(await ask('loadState', { data: slot.data }) ? '불러왔어요' : '저장한 상태를 불러오지 못했어요') }, back]), 'go');
    button(slot ? '덮어쓰기' : '여기에 저장', slot ? () => sheet(`${n}번 칸에 덮어쓸까요?`, [`${when(slot.time)} 상태가 지금 상태로 바뀌어요.`, { text: '덮어쓰기', danger: true, run: () => save(n) }, back])
      : () => { $('sheet').close(); save(n); });
    if (slot) button('지우기', () => sheet(`${n}번 칸을 지울까요?`, ['지우면 되돌릴 수 없어요.', { text: '지우기', danger: true, stay: true, run: async () => { await del('states', `${g.id}/${n}`).catch(() => {}); $('states').onclick(); } }, back]), 'danger');
    side.append(name, time, buttons);
    row.append(pic, side);
    return row;
  }), { text: '계속하기' }]);
};

// ---- Moving the buttons --------------------------------------------------------------------
// Each orientation keeps its own places: centre as a fraction of the play area, and size
let editing = null, selected = null, dragging = null;
const movable = [...document.querySelectorAll('[data-move]')];
const placeKey = () => innerWidth > innerHeight ? 'places-wide' : 'places-tall';
const places = () => editing ? editing.places : pref(placeKey(), {});

function arrange() {
  if ($('play').hidden) return;
  const now = places(), area = $('play').getBoundingClientRect();
  $('play').style.setProperty('--fade', editing ? editing.fade : pref('fade', 1));
  movable.forEach(el => { el.style.translate = ''; el.style.scale = ''; });
  const homes = movable.map(el => el.getBoundingClientRect());
  movable.forEach((el, i) => {
    const p = now[el.dataset.move], r = homes[i];
    if (!p || !r.width) return;
    const fit = (at, size, room) => { const half = Math.min(size * p.s, room) / 2; return Math.max(half, Math.min(room - half, at * room)); };
    el.style.scale = p.s;
    el.style.translate = `${fit(p.x, r.width, area.width) + area.x - r.x - r.width / 2}px ${fit(p.y, r.height, area.height) + area.y - r.y - r.height / 2}px`;
  });
}

function place(el) {
  const r = el.getBoundingClientRect(), a = $('play').getBoundingClientRect();
  return { s: 1, ...editing.places[el.dataset.move], x: (r.x + r.width / 2 - a.x) / a.width, y: (r.y + r.height / 2 - a.y) / a.height };
}

function choosePart(el) {
  selected = el;
  movable.forEach(m => m.classList.toggle('sel', m === el));
  $('edit-name').textContent = el ? el.dataset.move : '옮길 버튼을 끌어 보세요';
  $('edit-size').disabled = !el;
  $('edit-size').value = el ? editing.places[el.dataset.move]?.s ?? 1 : 1;
}

function startEdit() {
  setPref('pad', true);
  editing = { key: placeKey(), places: { ...pref(placeKey(), {}) }, fade: pref('fade', 1), stick: pref('stick', 'cross') };
  $('edit-fade').value = editing.fade;
  $('play').classList.add('editing');
  $('editbar').hidden = false;
  layout();
  choosePart(null);
  showStick();
}
function showStick() {
  segment($('sticks'), 'stick', editing.stick, v => { editing.stick = v; showStick(); });
  $('play').classList.toggle('joy', editing.stick === 'joy');
}
function endEdit() {
  choosePart(null);
  editing = dragging = null;
  $('play').classList.remove('editing');
  $('editbar').hidden = true;
  layout();
}
$('edit-size').oninput = () => {
  if (!selected) return;
  editing.places[selected.dataset.move] = { ...place(selected), s: +$('edit-size').value };
  arrange();
};
$('edit-fade').oninput = () => { editing.fade = +$('edit-fade').value; arrange(); };
$('edit-reset').onclick = () => { editing.places = {}; editing.fade = 1; $('edit-fade').value = 1; arrange(); choosePart(null); };
$('edit-cancel').onclick = () => { endEdit(); resume(); };
$('edit-done').onclick = () => {
  setPref(editing.key, editing.places); setPref('fade', editing.fade); setPref('stick', editing.stick);
  endEdit(); resume(); toast('버튼 위치를 저장했어요');
};
on($('play'), 'pointerdown', e => {
  const el = editing && !dragging && e.target.closest('[data-move]');
  if (!el) return;
  e.preventDefault();
  try { e.target.releasePointerCapture(e.pointerId); } catch {}
  choosePart(el);
  const p = place(el), a = $('play').getBoundingClientRect();
  dragging = { id: e.pointerId, el, p, dx: p.x * a.width - e.clientX, dy: p.y * a.height - e.clientY };
});
on(window, 'pointermove', e => {
  if (dragging?.id !== e.pointerId) return;
  const a = $('play').getBoundingClientRect(), { el, p, dx, dy } = dragging;
  editing.places[el.dataset.move] = { ...p, x: (e.clientX + dx) / a.width, y: (e.clientY + dy) / a.height };
  arrange();
});
on(window, 'pointerup pointercancel', e => { if (dragging?.id === e.pointerId) { editing.places[dragging.el.dataset.move] &&= place(dragging.el); dragging = null; } });
on(window, 'resize', () => {
  // Turning the device while editing goes on with the other orientation's places
  if (editing && editing.key !== placeKey()) { setPref(editing.key, editing.places); editing.key = placeKey(); editing.places = { ...pref(editing.key, {}) }; dragging = null; choosePart(null); }
  arrange();
});
layout();

on(document, 'visibilitychange', () => {
  if (!game) return;
  if (document.hidden) { send('pause'); audio?.suspend(); keeper?.pause(); }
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
  if (editing) return;
  const zone = e.target.closest('#dpad') ? 'dpad' : e.target.closest('.btn') ? 'btn' : null;
  if (!zone) return;
  e.preventDefault();
  try { e.target.releasePointerCapture(e.pointerId); } catch {}
  pointers.set(e.pointerId, zone);
  hold('p' + e.pointerId, keysAt(e.clientX, e.clientY, zone));
});
on(window, 'pointermove', e => { const zone = pointers.get(e.pointerId); if (zone) hold('p' + e.pointerId, keysAt(e.clientX, e.clientY, zone)); });
on(window, 'pointerup pointercancel', e => { if (pointers.delete(e.pointerId)) hold('p' + e.pointerId, []); });
on($('play'), 'touchstart touchmove', e => { if (!e.target.closest('nav, #editbar')) e.preventDefault(); });
on($('play'), 'contextmenu', e => e.preventDefault());

let pen = null;
const touch = (e, down) => {
  const r = $('bottom').getBoundingClientRect(), at = (v, a, n, m) => Math.max(0, Math.min(m - 1, Math.floor((v - a) / n * m)));
  send('touch', { x: at(e.clientX, r.x, r.width, 256), y: at(e.clientY, r.y, r.height, 192), down });
};
on($('bottom'), 'pointerdown', e => { if (pen !== null || editing) return; e.preventDefault(); pen = e.pointerId; try { $('bottom').setPointerCapture(pen); } catch {} touch(e, 1); });
on($('bottom'), 'pointermove', e => { if (e.pointerId === pen) touch(e, 1); });
on($('bottom'), 'pointerup pointercancel', e => { if (e.pointerId === pen) { pen = null; touch(e, 0); } });

const keymap = { KeyX: 0, KeyZ: 1, ShiftRight: 2, Backspace: 2, Enter: 3, ArrowRight: 4, ArrowLeft: 5, ArrowUp: 6, ArrowDown: 7, KeyW: 8, KeyQ: 9, KeyS: 10, KeyA: 11 };
const down = new Set;
on(window, 'keydown keyup', e => {
  if (!game || $('sheet').open || editing) return;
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
  if (!game || editing || !navigator.getGamepads) return;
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

// ---- Full screen and installing ------------------------------------------------------------
const root = document.documentElement, installed = navigator.standalone || matchMedia('(display-mode: standalone), (display-mode: fullscreen)').matches;
const isFull = () => !!(document.fullscreenElement || document.webkitFullscreenElement);
document.querySelectorAll('.full').forEach(b => {
  b.hidden = installed || !(document.fullscreenEnabled || document.webkitFullscreenEnabled);
  b.onclick = async () => {
    try {
      if (isFull()) await (document.exitFullscreen || document.webkitExitFullscreen).call(document);
      else await (root.requestFullscreen || root.webkitRequestFullscreen).call(root);
    } catch { toast('여기서는 전체화면을 켤 수 없어요'); }
  };
});
on(document, 'fullscreenchange webkitfullscreenchange', () => document.querySelectorAll('.full').forEach(b => b.textContent = isFull() ? '전체화면 끄기' : '전체화면'));
$('install').hidden = installed || window.top !== window || !navigator.maxTouchPoints || !('standalone' in navigator);
open().then(() => $('nostore').hidden = !memory);

// Offline use and home screen install, where the page is hosted on its own
if (window.top === window && location.protocol === 'https:') navigator.serviceWorker?.register('sw.js').catch(() => {});
skin();
list();
cloudReady.then(async () => {
  if (!cloud) return;
  $('where').textContent = '고른 게임은 이 기기 안에만 복사돼요. 게임 안에서 한 저장은 이 기기와 내 Claude 계정의 비공개 공간에 함께 보관돼요.';
  if (!game) await list();
  // Finish backups that were cut off last time
  for (const [id, meta] of saved) if (meta && meta.time !== meta.synced) cloudStore(id);
});
}
