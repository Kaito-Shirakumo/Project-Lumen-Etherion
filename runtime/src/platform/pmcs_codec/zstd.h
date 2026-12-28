#pragma once
#include <stddef.h>
// Subset of the stable C ABI provided by sdk/lib/libwwhd_zstd_static.a
extern "C" {
typedef struct ZSTD_CCtx_s ZSTD_CCtx;
enum ZSTD_cParameter { ZSTD_c_compressionLevel=100, ZSTD_c_checksumFlag=201 };
ZSTD_CCtx* ZSTD_createCCtx();
size_t ZSTD_freeCCtx(ZSTD_CCtx*);
size_t ZSTD_CCtx_setParameter(ZSTD_CCtx*,ZSTD_cParameter,int);
size_t ZSTD_compress2(ZSTD_CCtx*,void*,size_t,const void*,size_t);
unsigned ZSTD_isError(size_t);
size_t ZSTD_compressBound(size_t);
unsigned long long ZSTD_getFrameContentSize(const void*,size_t);
size_t ZSTD_findFrameCompressedSize(const void*,size_t);
size_t ZSTD_decompress(void*,size_t,const void*,size_t);
}
