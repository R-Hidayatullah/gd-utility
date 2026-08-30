// The single translation unit that compiles stb_vorbis.
//
// The decoder is third-party C compiled as C++; its warnings are not ours to
// fix, so they are quietened here rather than by editing the vendored file.

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif

#define STB_VORBIS_NO_STDIO 1
#include "stb_vorbis.c"
