// Runs one game. The page starts a fresh worker each time and talks to it with messages.
importScripts('noods.js');

const RATE = 32728.5; // Audio rate
let FPS = 59.8261; // The DS's frame rate
const SAVE = '/data/saves/game.sav', STATE = '/data/states/game.noo';
let m, audioPort, running = false, speed = 1, last = 0, debt = 0, audioDebt = 0;
let frames = 0, busy = 0, skip = 0, statTime = 0, saveTime = 0, timer = 0;
const spare = [];
const again = new MessageChannel(); // Continues without the browser's minimum timer delay
again.port1.onmessage = loop;

const read = path => { try { return m.FS.readFile(path); } catch { return null; } };

function flushSave() {
  if (!m._emu_flush_save()) return;
  const data = read(SAVE);
  if (data) postMessage({ type: 'save', data });
}

function sendAudio() {
  const n = m._emu_audio_size();
  if (!n) return;
  const at = m._emu_audio() >> 1, data = m.HEAP16.slice(at, at + n * 2);
  m._emu_audio_clear();
  audioPort?.postMessage(data, [data.buffer]);
}

function sendVideo() {
  const ptr = m._emu_video();
  if (!ptr) return;
  const gba = m._emu_is_gba(), size = 256 * 384 * 4;
  const buf = spare.pop() || new ArrayBuffer(size);
  new Uint8Array(buf).set(m.HEAPU8.subarray(ptr, ptr + size));
  postMessage({ type: 'frame', buf, gba }, [buf]);
}

function loop() {
  if (!running) return;
  try {
    const now = performance.now(), dt = Math.min(100, now - last) / 1000;
    last = now;
    debt = Math.min(debt + dt * FPS * speed, 4 * speed); // Drop time rather than spiral when too slow
    while (debt >= 1) {
      m._emu_frame();
      debt--;
      frames++;
      if (performance.now() - now > 12) break;
    }
    if (speed > 1) {
      audioDebt += dt * RATE;
      const n = Math.floor(audioDebt);
      audioDebt -= n;
      m._emu_fill(n);
    }
    sendAudio();
    sendVideo();
    busy += performance.now() - now;
    if (now - statTime >= 1000) {
      const actual = frames / FPS / ((now - statTime) / 1000);
      adjustSkip(actual, busy / (now - statTime));
      busy = 0;
      postMessage({ type: 'stats', speed: actual, sound: m._emu_sound_mode(), driver: m._emu_has_driver() });
      frames = 0;
      statTime = now;
    }
    if (now - saveTime >= 1000) { saveTime = now; flushSave(); }
    if (debt >= 1) again.port2.postMessage(0);
    else timer = setTimeout(loop, Math.max(0, (1 - debt) / (FPS * speed) * 1000 - 1));
  } catch (error) {
    running = false;
    postMessage({ type: 'crash', text: String(error?.message || error) });
  }
}

// Draw fewer frames when the chosen speed can't be reached, and go back once there's plenty of time to spare
function adjustSkip(actual, load) {
  const normal = speed - 1, reduced = speed * 2 - 1;
  let next = skip;
  if (speed > 1 && actual < speed * 0.96) next = reduced;
  else if (load < 0.6) next = normal;
  if (next !== skip) m._emu_skip(skip = next);
}

function resume() {
  if (running || !m) return;
  running = true;
  last = statTime = saveTime = performance.now();
  debt = audioDebt = frames = busy = 0;
  loop();
}

function pause() {
  running = false;
  clearTimeout(timer);
  if (m) flushSave();
}

// Replace all cheats; returns a number for each: 0, or which line of its code can't be used
const setCheats = text => m.ccall('emu_cheats', 'string', ['string'], [text]).split(' ').map(Number);

const handlers = {
  async start({ rom, save, name, port, cheats }) {
    try {
      audioPort = port;
      const mod = await NooDS();
      for (const dir of ['/rom', '/data', '/data/saves', '/data/states', '/data/cheats']) mod.FS.mkdir(dir);
      mod.FS.writeFile('/rom/' + name, rom, { canOwn: true }); // Kept as it is, without a copy
      if (save) mod.FS.writeFile(SAVE, save);
      const error = mod.ccall('emu_load', 'number', ['string'], ['/rom/' + name]);
      if (error) throw new Error('이 파일은 실행할 수 없어요. 게임 파일이 맞는지 확인해 주세요.');
      if (mod._emu_is_gba()) FPS = 59.7275;
      m = mod;
      if (cheats) setCheats(cheats);
      postMessage({ type: 'ready' });
      resume();
    } catch (error) {
      postMessage({ type: 'crash', text: String(error?.message || error) });
    }
  },
  speed({ value }) {
    speed = value;
    skip = value - 1;
    m?._emu_speed(value);
    debt = frames = busy = 0;
    statTime = performance.now();
  },
  key({ key, down }) { m?._emu_key(key, down); },
  touch({ x, y, down }) { m?._emu_touch(x, y, down); },
  recycle({ buf }) { if (spare.length < 3) spare.push(buf); },
  audio({ port }) { audioPort = port; }, // The page had to set up its sound again
  pause, resume,
  saveState({ id }) {
    const data = m._emu_save_state() && read(STATE);
    postMessage({ type: 'reply', id, data });
  },
  loadState({ id, data }) {
    m.FS.writeFile(STATE, data);
    postMessage({ type: 'reply', id, data: !!m._emu_load_state() });
  },
  cheats({ id, text }) { postMessage({ type: 'reply', id, data: m ? setCheats(text) : null }); },
  flush({ id }) { if (m) { pause(); } postMessage({ type: 'reply', id, data: m ? read(SAVE) : null }); },
};
onmessage = ({ data }) => handlers[data.type]?.(data);
