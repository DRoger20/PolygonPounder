/*
 * The one translation unit that compiles miniaudio. stb_vorbis (bundled with miniaudio) is included first in header
 * only mode so miniaudio enables its Ogg Vorbis decoder, and its implementation must come after miniaudio's.
 */

#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
