// Header view of the vendored stb_vorbis decoder.
//
// stb_vorbis ships as a single .c holding both the declarations and the
// implementation; STB_VORBIS_HEADER_ONLY selects the first half. The
// implementation is compiled exactly once, by stb_vorbis_impl.cpp.
//
// STB_VORBIS_NO_STDIO is set because every stream this program decodes is
// already in memory, and it drops the FILE* entry points along with their
// includes.

#ifndef GDARC_STB_VORBIS_H
#define GDARC_STB_VORBIS_H

#define STB_VORBIS_NO_STDIO 1
#define STB_VORBIS_HEADER_ONLY 1
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

#endif  // GDARC_STB_VORBIS_H
