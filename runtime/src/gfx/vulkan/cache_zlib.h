#pragma once
#if defined(PMCS_CNFP01) && !__has_include(<zlib.h>)
// The Windows SDK links static zlib but may omit its development headers.
using uLongf = unsigned long;
using uLong = unsigned long;
using Bytef = unsigned char;
extern "C" uLong compressBound(uLong);
extern "C" int compress2(Bytef*, uLongf*, const Bytef*, uLong, int);
extern "C" int uncompress(unsigned char*, uLongf*, const unsigned char*, unsigned long);
constexpr int Z_OK = 0;
#else
#include <zlib.h>
#endif
