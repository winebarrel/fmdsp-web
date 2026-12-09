/*
 * Web (Emscripten) frontend for 98fmplayer.
 * Based on sdl/main.c of https://github.com/takamichih/fmplayer
 *
 * Copyright (c) 2016, Takamichi Horikawa
 * Copyright (c) 2026, winebarrel
 * All rights reserved.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 * See LICENSE for the full license text.
 */
#include <SDL.h>
#include <emscripten.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "pacc/pacc.h"
#include "fmdsp/fmdsp-pacc.h"
#include "fmdsp/font.h"
#include "libopna/opna.h"
#include "libopna/opnatimer.h"
#include "fmdriver/fmdriver.h"
#include "common/fmplayer_file.h"
#include "common/fmplayer_common.h"
#include "common/fmplayer_fontrom.h"
#include "fft/fft.h"

bool loadgl(void);

enum {
  SRATE = 55467,
  // larger than the native version: the browser audio callback runs
  // on the main thread together with rendering
  BUFLEN = 4096,
};

static struct {
  struct opna opna;
  struct opna_timer timer;
  struct fmdriver_work work;
  struct fmplayer_file *fmfile;
  struct fmplayer_fft_data fftdata;
  struct fmplayer_fft_input_data fftin;
  SDL_Window *win;
  SDL_AudioDeviceID adev;
  struct ppz8 ppz8;
  char adpcmram[OPNA_ADPCM_RAM_SIZE];
  struct fmdsp_pacc *fp;
  struct pacc_vtable pacc;
  struct pacc_ctx *pc;
  int scale;
  struct fmdsp_font font16;
  bool paused;
} g = {
  .scale = 1,
};

// Emscripten is single threaded here: the audio callback and the main loop
// never run concurrently, so no locking is needed for fftdata.
static void audiocb(void *ptr, Uint8 *bufptr, int len) {
  (void)ptr;
  int frames = len / (sizeof(int16_t)*2);
  int16_t *buf = (int16_t *)bufptr;
  memset(buf, 0, len);
  opna_timer_mix(&g.timer, buf, frames);
  fft_write(&g.fftdata, buf, frames);
}

static void js_error(const char *msg, const char *detail) {
  EM_ASM({
    if (Module.onPlayerError) Module.onPlayerError(UTF8ToString($0), UTF8ToString($1));
  }, msg, detail);
}

static void set_paused(bool paused) {
  if (!g.adev) return;
  g.paused = paused;
  g.work.paused = paused;
  SDL_PauseAudioDevice(g.adev, paused);
  EM_ASM({
    if (Module.onPlayerPause) Module.onPlayerPause(!!$0);
  }, paused);
}

// Called from JS after the dropped files are written to MEMFS.
// Returns 1 on success.
EMSCRIPTEN_KEEPALIVE
int web_open(const char *path) {
  enum fmplayer_file_error error;
  struct fmplayer_file *file = fmplayer_file_alloc(path, &error);
  if (!file) {
    js_error("cannot open file", fmplayer_file_strerror(error));
    return 0;
  }
  if (g.adev) SDL_LockAudioDevice(g.adev);
  fmplayer_file_free(g.fmfile);
  g.fmfile = file;
  fmplayer_init_work_opna(&g.work, &g.ppz8, &g.opna, &g.timer, &g.adpcmram);
  fmplayer_file_load(&g.work, g.fmfile, 1);
  if (g.fmfile->filename_sjis) {
    fmdsp_pacc_set_filename_sjis(g.fp, g.fmfile->filename_sjis);
  }
  fmdsp_pacc_update_file(g.fp);
  fmdsp_pacc_comment_reset(g.fp);
  if (!g.adev) {
    SDL_AudioSpec aspec = {
      .freq = SRATE,
      .format = AUDIO_S16SYS,
      .channels = 2,
      .samples = BUFLEN,
      .callback = audiocb,
    };
    g.adev = SDL_OpenAudioDevice(0, 0, &aspec, 0, 0);
    if (!g.adev) {
      js_error("cannot open audio device", SDL_GetError());
      return 0;
    }
  } else {
    SDL_UnlockAudioDevice(g.adev);
  }
  set_paused(false);
  return 1;
}

EMSCRIPTEN_KEEPALIVE
void web_toggle_pause(void) {
  set_paused(!g.paused);
}

static void mask_set(int p, bool shift, bool control) {
  if (!control) {
    if (p >= 11) return;
    static const unsigned masktbl[11] = {
      LIBOPNA_CHAN_FM_1,
      LIBOPNA_CHAN_FM_2,
      LIBOPNA_CHAN_FM_3,
      LIBOPNA_CHAN_FM_4,
      LIBOPNA_CHAN_FM_5,
      LIBOPNA_CHAN_FM_6,
      LIBOPNA_CHAN_SSG_1,
      LIBOPNA_CHAN_SSG_2,
      LIBOPNA_CHAN_SSG_3,
      LIBOPNA_CHAN_DRUM_ALL,
      LIBOPNA_CHAN_ADPCM,
    };
    unsigned mask = masktbl[p];
    if (shift) {
      opna_set_mask(&g.opna, ~mask);
      ppz8_set_mask(&g.ppz8, -1);
    } else {
      opna_set_mask(&g.opna, opna_get_mask(&g.opna) ^ mask);
    }
  } else {
    if (p >= 8) return;
    unsigned mask = 1u<<p;
    if (shift) {
      ppz8_set_mask(&g.ppz8, ~mask);
      opna_set_mask(&g.opna, -1);
    } else {
      ppz8_set_mask(&g.ppz8, ppz8_get_mask(&g.ppz8) ^ mask);
    }
  }
}

// Called from JS when the displayed size changes: render at an integer
// multiple of 640x400 and let CSS fit the canvas to the screen.
EMSCRIPTEN_KEEPALIVE
void web_set_scale(int scale) {
  if (scale < 1) scale = 1;
  if (scale > 6) scale = 6;
  if (scale == g.scale) return;
  g.scale = scale;
  SDL_SetWindowSize(g.win, PC98_W*g.scale, PC98_H*g.scale);
  g.pacc.viewport_scale(g.pc, g.scale);
}

static void handle_keydown(const SDL_KeyboardEvent *key) {
  const SDL_Scancode sc = key->keysym.scancode;
  const bool shift = key->keysym.mod & KMOD_SHIFT;
  const bool ctrl = key->keysym.mod & KMOD_CTRL;
  if (SDL_SCANCODE_F1 <= sc && sc <= SDL_SCANCODE_F12) {
    if (ctrl) {
      fmdsp_pacc_palette(g.fp, sc - SDL_SCANCODE_F1);
    } else {
      switch (sc) {
      case SDL_SCANCODE_F6:
        if (g.fmfile) {
          // web_open frees g.fmfile, so keep our own copy of the path
          char *path = strdup(g.fmfile->path);
          if (path) web_open(path);
          free(path);
        }
        break;
      case SDL_SCANCODE_F7:
        web_toggle_pause();
        break;
      case SDL_SCANCODE_F11:
        if (shift) {
          fmdsp_pacc_set_right_mode(
            g.fp, (fmdsp_pacc_right_mode(g.fp) + 1) % FMDSP_RIGHT_MODE_CNT);
        } else {
          fmdsp_pacc_set_left_mode(
            g.fp, (fmdsp_pacc_left_mode(g.fp) + 1) % FMDSP_LEFT_MODE_CNT);
        }
        break;
      default:
        break;
      }
    }
    return;
  }
  if (SDL_SCANCODE_1 <= sc && sc <= SDL_SCANCODE_0) {
    mask_set(sc - SDL_SCANCODE_1, shift, ctrl);
    return;
  }
  switch (sc) {
  case SDL_SCANCODE_SPACE:
    web_toggle_pause();
    break;
  case SDL_SCANCODE_MINUS:
    mask_set(10, shift, ctrl);
    break;
  case SDL_SCANCODE_EQUALS:
    opna_set_mask(&g.opna, ~opna_get_mask(&g.opna));
    ppz8_set_mask(&g.ppz8, ~ppz8_get_mask(&g.ppz8));
    break;
  case SDL_SCANCODE_BACKSLASH:
    opna_set_mask(&g.opna, 0);
    ppz8_set_mask(&g.ppz8, 0);
    break;
  case SDL_SCANCODE_UP:
    if (shift) fmdsp_pacc_comment_scroll(g.fp, false);
    break;
  case SDL_SCANCODE_DOWN:
    if (shift) fmdsp_pacc_comment_scroll(g.fp, true);
    break;
  default:
    break;
  }
}

static void frame(void) {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    if (e.type == SDL_KEYDOWN) handle_keydown(&e.key);
  }
  memcpy(&g.fftin.fdata, &g.fftdata, sizeof(g.fftdata));
  fmdsp_pacc_render(g.fp);
  SDL_GL_SwapWindow(g.win);
}

static int fail(const char *msg) {
  js_error(msg, SDL_GetError());
  SDL_Quit();
  return 1;
}

int main(void) {
  fft_init_table();
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) return fail("cannot initialize SDL");

  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
  // WebGL 1 == OpenGL ES 2.0.
  // pacc-gl.c's ES 3 path uploads textures with the unsized internal format
  // GL_RED, which WebGL 2 rejects (it needs GL_R8), so use the ES 2 path that
  // uses GL_LUMINANCE instead.
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);

  g.win = SDL_CreateWindow(
    "FMDSP Web",
    SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
    PC98_W, PC98_H,
    SDL_WINDOW_OPENGL);
  if (!g.win) return fail("cannot create window");
  if (!SDL_GL_CreateContext(g.win)) return fail("cannot create WebGL context");
  if (!loadgl()) return fail("cannot load OpenGL functions");

  g.pc = pacc_init_gl(PC98_W, PC98_H, &g.pacc);
  if (!g.pc) return fail("cannot initialize pacc");
  g.fp = fmdsp_pacc_alloc();
  if (!g.fp) return fail("cannot allocate fmdsp");
  if (!fmdsp_pacc_init(g.fp, g.pc, &g.pacc)) return fail("cannot initialize fmdsp");
  fmdsp_pacc_set(g.fp, &g.work, &g.opna, &g.fftin);
  fmplayer_font_rom_load(&g.font16);
  fmdsp_pacc_set_font16(g.fp, &g.font16);

  EM_ASM({
    if (Module.onPlayerReady) Module.onPlayerReady();
  });
  emscripten_set_main_loop(frame, 0, false);
  return 0;
}
