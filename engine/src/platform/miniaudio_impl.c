/* miniaudio_impl.c -- miniaudio's implementation, compiled once (Linux builds only; see platform/xaudio_linux.h).
   The header is engine/external/miniaudio/miniaudio.h, 0.11.25, fetched by build.sh -- public domain or MIT-0.
   Only what audio.h needs: playback devices and the mp3 / wav / flac decoders. No capture, no engine, no node graph. */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"
