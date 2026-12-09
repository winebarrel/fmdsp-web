// Glue between the page and fmplayer.wasm (built from web/main.c).

const SONG_EXTS = ['.m', '.m2', '.mz', '.opi', '.ovi', '.ozi'];
const ROM_SIZE = 8192;
// fmplayer_drumrom_unix.c reads $HOME/.local/share/98fmplayer/ym2608_adpcm_rom.bin
const DATA_DIR = '/home/web_user/.local/share/98fmplayer';
const ROM_PATH = `${DATA_DIR}/ym2608_adpcm_rom.bin`;
const SONG_DIR = '/songs';

const screen = document.getElementById('screen');
const statusEl = document.getElementById('status');
const romStatusEl = document.getElementById('rom-status');

let statusTimer = 0;
function setStatus(text, isError = false) {
  statusEl.textContent = text;
  statusEl.classList.toggle('error', isError);
  statusEl.classList.remove('idle');
  clearTimeout(statusTimer);
  statusTimer = setTimeout(() => statusEl.classList.add('idle'), isError ? 10000 : 4000);
}

// ---- IndexedDB: keep the user's drum ROM between visits ----

function openDb() {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open('fmdsp-web', 1);
    req.onupgradeneeded = () => req.result.createObjectStore('files');
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function idbGet(key) {
  const db = await openDb();
  return new Promise((resolve, reject) => {
    const req = db.transaction('files').objectStore('files').get(key);
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function idbPut(key, value) {
  const db = await openDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction('files', 'readwrite');
    tx.objectStore('files').put(value, key);
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error);
  });
}

function showRomStatus(loaded) {
  romStatusEl.textContent = loaded ? '（ROM 読み込み済み）' : '（ROM 未登録: リズムなしで再生します）';
}

// ---- Emscripten module ----

let romBytes = null;
try {
  romBytes = (await idbGet('ym2608_adpcm_rom.bin')) ?? null;
} catch (e) {
  console.warn('IndexedDB is not available', e);
}
showRomStatus(!!romBytes);

const Module = {
  canvas: document.getElementById('canvas'),
  preRun: [
    () => {
      Module.FS.mkdirTree(DATA_DIR);
      Module.FS.mkdirTree(SONG_DIR);
      if (romBytes) Module.FS.writeFile(ROM_PATH, romBytes);
    },
  ],
  print: (text) => console.log(text),
  printErr: (text) => console.warn(text),
  onPlayerReady() {
    setStatus('曲ファイルをドロップしてください');
    fitCanvas();
  },
  onPlayerError(msg, detail) {
    setStatus(`エラー: ${msg} (${detail})`, true);
  },
  onPlayerPause(paused) {
    if (paused) setStatus('一時停止中');
    else setStatus(`再生中: ${currentSong ?? ''}`);
  },
};
window.Module = Module;

const script = document.createElement('script');
script.src = 'fmplayer.js';
script.onerror = () => setStatus('fmplayer.js を読み込めませんでした', true);
document.body.append(script);

// ---- Audio: browsers only start audio after a user gesture ----

function resumeAudio() {
  const ctx = Module.SDL2?.audioContext;
  if (ctx && ctx.state !== 'running') ctx.resume();
  return !ctx || ctx.state === 'running';
}
for (const type of ['pointerdown', 'keydown']) {
  window.addEventListener(type, resumeAudio, { capture: true });
}

// Keep the browser from acting on the keys the player uses.
window.addEventListener('keydown', (e) => {
  const fkey = /^F([1-9]|1[0-2])$/.test(e.key);
  const own = ['F6', 'F7', 'F11'].includes(e.key) || (e.ctrlKey && fkey) || e.key === ' ';
  if (own) e.preventDefault();
}, { capture: true });

// ---- Full screen layout ----

const canvas = Module.canvas;
canvas.addEventListener('contextmenu', (e) => e.preventDefault());

// CSS fits the canvas to the window; render at the next integer multiple of
// 640x400 so that the browser only ever scales the image down.
function fitCanvas() {
  if (!Module._web_set_scale) return;
  const ratio = (canvas.getBoundingClientRect().width * devicePixelRatio) / 640;
  const scale = Math.max(1, Math.ceil(ratio - 0.01));
  Module._web_set_scale(scale);
  canvas.classList.toggle('pixelated', Math.abs(ratio - Math.round(ratio)) < 0.01);
}
window.addEventListener('resize', fitCanvas);

function toggleFullscreen() {
  if (document.fullscreenElement) document.exitFullscreen();
  else document.documentElement.requestFullscreen?.();
}

// ---- Help overlay ----

const help = document.getElementById('help');
const helpHint = document.getElementById('help-hint');

function setHelp(open) {
  help.hidden = !open;
}

let hintTimer = 0;
function showHint() {
  helpHint.classList.remove('idle');
  clearTimeout(hintTimer);
  hintTimer = setTimeout(() => helpHint.classList.add('idle'), 5000);
}
showHint();
window.addEventListener('pointermove', showHint);

help.addEventListener('click', (e) => {
  if (e.target === help) setHelp(false);
});

window.addEventListener('keydown', (e) => {
  if (e.key === '?') {
    setHelp(help.hidden);
  } else if (e.key === 'Escape') {
    setHelp(false);
  } else if (e.key === 'f' && !e.ctrlKey && !e.metaKey && !e.altKey) {
    toggleFullscreen();
  }
});

// ---- Drag and drop ----

let currentSong = null;

function extOf(name) {
  const i = name.lastIndexOf('.');
  return i < 0 ? '' : name.slice(i).toLowerCase();
}

function isRom(file) {
  return file.size === ROM_SIZE && ['.bin', '.rom'].includes(extOf(file.name));
}

function clearSongDir() {
  for (const name of Module.FS.readdir(SONG_DIR)) {
    if (name !== '.' && name !== '..') Module.FS.unlink(`${SONG_DIR}/${name}`);
  }
}

async function handleFiles(files) {
  if (!Module.FS) {
    setStatus('まだ読み込み中です', true);
    return;
  }

  const rom = files.find(isRom);
  if (rom) {
    const bytes = new Uint8Array(await rom.arrayBuffer());
    Module.FS.writeFile(ROM_PATH, bytes);
    try {
      await idbPut('ym2608_adpcm_rom.bin', bytes);
    } catch (e) {
      console.warn('cannot save the ROM to IndexedDB', e);
    }
    showRomStatus(true);
  }

  const others = files.filter((f) => f !== rom);
  if (others.length === 0) {
    if (rom) setStatus('リズム音源 ROM を登録しました（次の曲から有効）');
    return;
  }

  const song = others.find((f) => SONG_EXTS.includes(extOf(f.name))) ?? others[0];
  clearSongDir();
  for (const f of others) {
    Module.FS.writeFile(`${SONG_DIR}/${f.name}`, new Uint8Array(await f.arrayBuffer()));
  }

  if (Module.ccall('web_open', 'number', ['string'], [`${SONG_DIR}/${song.name}`])) {
    currentSong = song.name;
    screen.classList.add('playing');
    setStatus(resumeAudio()
      ? `再生中: ${song.name}`
      : `再生中: ${song.name}（音が出ない場合は画面をクリック）`);
  }
}

screen.addEventListener('dragover', (e) => {
  e.preventDefault();
  e.dataTransfer.dropEffect = 'copy';
  screen.classList.add('dragover');
});
screen.addEventListener('dragleave', () => screen.classList.remove('dragover'));
screen.addEventListener('drop', (e) => {
  e.preventDefault();
  screen.classList.remove('dragover');
  handleFiles([...e.dataTransfer.files]);
});
// Dropping outside the screen should not navigate away from the player.
window.addEventListener('dragover', (e) => e.preventDefault());
window.addEventListener('drop', (e) => e.preventDefault());
