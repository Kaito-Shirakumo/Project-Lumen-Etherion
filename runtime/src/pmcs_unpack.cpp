#include "runtime.h"
#include "write_watch.h"
namespace gfxvk { void pmcs_archive_ready(uint32_t,uint32_t); }
#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <list>
#include <iterator>
#include <thread>
#include <fstream>
#include <filesystem>

namespace {
// Keep immutable *unrelocated* data across field generations. A guest heap
// address is not an archive ID. Compare the entire input before reusing it.
struct Archive {
    unsigned packed,size;
    bool warm;
    std::shared_ptr<uint8_t[]> bytes;
};
constexpr size_t limit=512ull<<20;
std::mutex cacheLock;
std::list<Archive> recent;
size_t resident=0;

std::shared_ptr<uint8_t[]> lookup(const uint8_t* src,unsigned packed,unsigned size) {
    std::lock_guard guard(cacheLock);
    for (auto it=recent.begin();it!=recent.end();++it) {
        if (it->size!=size || it->packed!=packed ||
            std::memcmp(it->bytes.get(),src,packed)) continue;
        recent.splice(recent.begin(),recent,it);
        return recent.front().bytes;
    }
    return {};
}

// CNFP01 LzArcFile decoder (0233C76C). One flag byte covers eight tokens.
// Back references repeat the already decoded pattern, including short runs.
bool expand(const uint8_t* src, size_t bytes, uint8_t* out, size_t size) {
    size_t i=8, pos=0;
    while (pos<size) {
        if (i>=bytes) return false;
        unsigned flags=src[i++];
        if (!flags && bytes-i>=8 && size-pos>=8) {
            std::memcpy(out+pos,src+i,8);
            pos+=8;
            i+=8;
            continue;
        }
        for (unsigned bit=128;bit && pos<size;bit>>=1) {
            if (i>=bytes) return false;
            if (!(flags&bit)) {
                out[pos++]=src[i++];
                continue;
            }
            if (bytes-i<2) return false;
            unsigned token=(unsigned(src[i])<<8)|src[i+1];
            i+=2;
            const unsigned type=token>>12;
            size_t length=type+1;
            if (type<2) {
                if (bytes-i<=type) return false;
                token=(token<<8)|src[i++];
                if (type) token=(token<<8)|src[i++];
                length=((token>>12)&65535)+(type ? 273 : 17);
            }
            const size_t offset=(token&4095)+1;
            if (offset>pos) return false;
            length=std::min(length,size-pos);
            uint8_t* dst=out+pos;
            if (length<=16 && offset>=16 && size-pos>=16)
                std::memcpy(dst,dst-offset,16);
            else if (offset==1) std::memset(dst,dst[-1],length);
            else {
                size_t copied=std::min(offset,length);
                std::memcpy(dst,dst-offset,copied);
                while (copied<length) {
                    const size_t next=std::min(copied,length-copied);
                    std::memcpy(dst+copied,dst,next);
                    copied+=next;
                }
            }
            pos+=length;
        }
    }
    return true;
}
void remember(unsigned packed,unsigned size,const std::shared_ptr<uint8_t[]>& entry,bool warm=false) {
    std::lock_guard guard(cacheLock);
    recent.push_front({packed,size,warm,entry});
    resident+=size_t(packed)+size;
    while (resident>limit) {
        // A stream of small NPC archives must not evict the maps warmed
        // during startup before the first visit to Port Prisma.
        auto victim=std::find_if(recent.rbegin(),recent.rend(),[](const Archive& a){return !a.warm;});
        if (victim==recent.rend()) victim=recent.rbegin();
        resident-=victim->packed+victim->size;
        recent.erase(std::prev(victim.base()));
    }
}

// Read only from a private file handle. No guest addresses or Vulkan
// resources are touched on the worker. Validate against guest bytes on use.
void warm_map(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    auto word=[&]() {
        uint8_t b[4]{};
        file.read(reinterpret_cast<char*>(b),4);
        return (unsigned(b[0])<<24)|(unsigned(b[1])<<16)|(unsigned(b[2])<<8)|b[3];
    };
    const unsigned length=word();
    word();
    const unsigned count=word();
    if (!file || count>4096 || length>(128u<<20)) return;
    for (unsigned i=0;i<count;++i) {
        file.seekg(12+i*148+128);
        const unsigned offset=word(),packed=word();
        word();
        const unsigned size=word();
        if (!file || offset>length || packed>length-offset) break;
        if (size<(4u<<20) || packed<9 || packed>=size || size_t(size)+packed>limit/3) continue;
        std::shared_ptr<uint8_t[]> entry(new uint8_t[packed+size]);
        file.seekg(offset);
        file.read(reinterpret_cast<char*>(entry.get()),packed);
        if (!file || entry[0]!=0x13 || entry[4]!=0x11 || lookup(entry.get(),packed,size)) continue;
        if (expand(entry.get(),packed,entry.get()+packed,size) && !lookup(entry.get(),packed,size))
            remember(packed,size,entry,true);
    }
}
}

void pmcs_warm_maps(const std::string& archive) {
    static std::jthread worker([archive] {
        try {
            auto dir=std::filesystem::path(archive).parent_path();
            warm_map(dir/"Fld_AD_Town_map.lzarc");
            warm_map(dir/"COMMON_WORLDMAP.lzarc");
            for (auto stage:{"R1_Tutorial","TN_RedArea","TN_YellowArea","TN_BlueArea","TN_PortArea","Y1_MountainGate"})
                warm_map(dir/(std::string("Fld_")+stage+"_map.lzarc"));
        } catch (const std::exception&) {} // optional, normal guest load remains available
    });
}

namespace pmcs::manual {
// Standalone .lz files have a 16-byte header, archive entries have eight.
bool expand_layout(const uint8_t* src,size_t bytes,uint8_t* dst,size_t size) {
    return bytes>=16 && expand(src+8,bytes-8,dst,size);
}
}

// Leave the guest's archive index, DCFlushRange and completion notification
// in place. In-place archives need a private copy of overlapping input.
extern "C" int pmcs_unpack(unsigned source,unsigned packed,unsigned dest,unsigned size) {
    if (size<65536 || packed<9 || packed>=size ||
        source<mem::kMem2Start || source>=mem::kMem2End || packed>mem::kMem2End-source ||
        dest<mem::kMem2Start || dest>=mem::kMem2End || size>mem::kMem2End-dest) return 0;
    auto* src=reinterpret_cast<uint8_t*>(mem::ptr(source));
    if (src[0]!=0x13 || src[4]!=0x11) return 0;
    const auto start=std::chrono::steady_clock::now();
    auto* dst=reinterpret_cast<uint8_t*>(mem::ptr(dest));
    auto publish=[&](const uint8_t* decoded) {
        // Retiring a zone can leave thousands of protected texture pages
        // in the heap. Announce the bulk write once, before the first byte.
        {
            wwatch::HostWrite write(dest,size);
            std::memcpy(dst,decoded,size);
        }
        gfxvk::pmcs_archive_ready(dest,size);
    };
    if (size>=4*1024*1024 && size_t(packed)+size<=limit/3) {
        if (auto hit=lookup(src,packed,size)) {
            publish(hit.get()+packed);
            if (size>=4194304)
                LOG("[Laden] LZ-Cache %.1f MiB in %.1f ms",size/1048576.,
                    std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
            return 1;
        }
        try {
            const size_t cost=size_t(packed)+size;
            std::shared_ptr<uint8_t[]> entry(new uint8_t[cost]);
            std::memcpy(entry.get(),src,packed);
            if (!expand(entry.get(),packed,entry.get()+packed,size)) return 0;
            remember(packed,size,entry);
            publish(entry.get()+packed);
            if (size>=4194304)
                LOG("[Laden] LZ-Archiv %.1f MiB in %.1f ms",size/1048576.,
                    std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
            return 1;
        } catch (const std::bad_alloc&) {
            // The cache is optional. Fall through to the direct decoder.
        }
    }
    std::unique_ptr<uint8_t[]> copy;
    if (source<dest+size && dest<source+packed) {
        copy.reset(new(std::nothrow) uint8_t[packed]);
        if (!copy) return 0;
        std::memcpy(copy.get(),src,packed);
    }
    if (!expand(copy ? copy.get() : src,packed,dst,size)) {
        if (copy) std::memcpy(src,copy.get(),packed);
        return 0;
    }
    if (size>=4194304)
        LOG("[Laden] LZ-Archiv %.1f MiB in %.1f ms",size/1048576.,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    return 1;
}
