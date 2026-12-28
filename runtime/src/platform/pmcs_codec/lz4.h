#pragma once
// C entry points used from sdk/lib/liblz4.a
extern "C" {
int LZ4_compress_default(const char*,char*,int,int);
int LZ4_decompress_safe(const char*,char*,int,int);
int LZ4_decompress_safe_usingDict(const char*,char*,int,int,const char*,int);
}
