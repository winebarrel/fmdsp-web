FMP := fmplayer
OUT := public

SRCS := web/main.c \
	$(FMP)/pacc/pacc-gl.c \
	$(FMP)/fmdsp/fmdsp-pacc.c \
	$(FMP)/fmdsp/font_fmdsp_small.c \
	$(FMP)/fmdsp/font_rom.c \
	$(FMP)/fmdsp/fmdsp_platform_unix.c \
	$(FMP)/libopna/opna.c \
	$(FMP)/libopna/opnafm.c \
	$(FMP)/libopna/opnassg.c \
	$(FMP)/libopna/opnassg-sinc-c.c \
	$(FMP)/libopna/opnadrum.c \
	$(FMP)/libopna/opnaadpcm.c \
	$(FMP)/libopna/opnatimer.c \
	$(FMP)/fmdriver/fmdriver_pmd.c \
	$(FMP)/fmdriver/fmdriver_fmp.c \
	$(FMP)/fmdriver/fmdriver_common.c \
	$(FMP)/fmdriver/ppz8.c \
	$(FMP)/common/fmplayer_file.c \
	$(FMP)/common/fmplayer_file_unix.c \
	$(FMP)/common/fmplayer_work_opna.c \
	$(FMP)/common/fmplayer_drumrom_unix.c \
	$(FMP)/common/fmplayer_fontrom_unix.c \
	$(FMP)/fft/fft.c

CFLAGS := -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-unknown-attributes \
	-DLIBOPNA_ENABLE_LEVELDATA -DPACC_GL_ES \
	-I$(FMP) -I$(FMP)/sdl \
	-sUSE_SDL=2

LDFLAGS := -sUSE_SDL=2 \
	-sMIN_WEBGL_VERSION=1 -sMAX_WEBGL_VERSION=1 \
	-sALLOW_MEMORY_GROWTH=1 \
	-sFORCE_FILESYSTEM=1 \
	-sEXPORTED_FUNCTIONS=_main,_web_open,_web_toggle_pause,_web_set_scale \
	-sEXPORTED_RUNTIME_METHODS=FS,ccall \
	-sENVIRONMENT=web

.PHONY: all clean

all: $(OUT)/fmplayer.js $(OUT)/LICENSE.fmplayer.txt

$(OUT)/fmplayer.js: $(SRCS)
	emcc $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS)

$(OUT)/LICENSE.fmplayer.txt: $(FMP)/LICENSE
	cp $< $@

clean:
	rm -f $(OUT)/fmplayer.js $(OUT)/fmplayer.wasm $(OUT)/LICENSE.fmplayer.txt
