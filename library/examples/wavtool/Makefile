# The codec on a Mac or Linux computer. Run ../../../setup.sh first.
#   make              the small model, the one radios and microcontrollers run  -> nvtool
#   make MODEL=full   Opus's full-size FARGAN: better sound, more processor     -> nvtool-full
# Both read and write the same 6-byte frames. The models differ only in how they turn frames back into sound.
L = ../..
MODEL ?= small
CFLAGS = -O3 -ffast-math -w -DHAVE_CONFIG_H -DFLOAT_APPROX=1
ifeq ($(MODEL),full)
OUT = nvtool-full
CODEC = build/full
else
OUT = nvtool
CODEC = $(L)/src/codec
endif

$(OUT): nvtool.c $(L)/src/neural_voice.c
ifeq ($(MODEL),full)
	mkdir -p $(CODEC) && cp -R $(L)/src/codec/. $(CODEC)/ && cp $(L)/full/fargan_data.c $(L)/full/fargan_data.h $(CODEC)/
endif
	$(CC) $(CFLAGS) -I$(L)/include -I$(L)/src -I$(CODEC) nvtool.c $(L)/src/neural_voice.c $(CODEC)/*.c $(LDFLAGS) -lm -o $@
clean:
	rm -rf nvtool nvtool-full build
