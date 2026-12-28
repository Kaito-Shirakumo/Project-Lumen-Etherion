// Extra Cafe imports used by the CNFP01 executable.
#include "../runtime.h"
#include "../pmcs_boot.h"

// zlib's uLong is unsigned long on Windows. The SDK links libzlibstatic.
extern "C" unsigned long crc32(unsigned long, const unsigned char*, unsigned int);
HLE(zlib125, crc32) {
    const uint32_t data = arg(c,1);
    ret(c, uint32_t(::crc32(arg(c,0), data ? mem::ptr(data) : nullptr, arg(c,2))));
}

#include "../savestate.h"
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {
struct UnitHeap {
    uint32_t first, stride, count;
    std::vector<uint32_t> free;
    std::vector<bool> used;
};
std::mutex unit_mutex;
std::unordered_map<uint32_t, UnitHeap> units;
}
// CNFP01 allocates actors from unit heaps. The guest descriptor contains
// bounds but not the host's ordered free list. Reusing the live list after
// a rewind can hand the game a block that still holds a restored actor.
void unit_ss_save(ss::Writer& w) {
    std::lock_guard lock(unit_mutex);
    w.u32(uint32_t(units.size()));
    for (const auto& [base, h] : units) {
        w.u32(base);
        w.u32(h.first);
        w.u32(h.stride);
        w.u32(h.count);
        w.u32(uint32_t(h.free.size()));
        for (auto addr : h.free) w.u32(addr);
    }
}

// Decode and allocate before touching live state. Commit by swap while
// guest workers are still parked.
std::function<void()> unit_ss_prepare(ss::Reader r) {
    decltype(units) pending;
    auto n = r.u32();
    if (!r.ok || n > size_t(r.e - r.p) / 20) return {};
    uint64_t total = 0;
    while (n--) {
        auto base = r.u32();
        UnitHeap h{r.u32(), r.u32(), r.u32()};
        const auto free_count = r.u32();
        const uint64_t end = uint64_t(h.first) + uint64_t(h.stride) * h.count;
        const auto inside = [&](uint32_t start, uint32_t size) {
            return base >= start && end <= uint64_t(start) + size;
        };
        if (!r.ok || uint64_t(base) + 0x50 > h.first || !h.count ||
            h.stride < 4 || ((h.first | h.stride) & 3) ||
            (!inside(mem::kMem2Start, mem::kMem2End - mem::kMem2Start) &&
             !inside(mem::kMem1, mem::kMem1Size) && !inside(mem::kFgBucket, mem::kFgBucketSize)) ||
            (total += h.count) > (1ull << 29) || free_count > h.count ||
            free_count > size_t(r.e - r.p) / 4) return {};
        h.used.assign(h.count, true);
        h.free.reserve(free_count);
        for (uint32_t i = 0; i < free_count; ++i) {
            auto addr = r.u32();
            auto index = (addr - h.first) / h.stride;
            if (addr < h.first || addr >= end || (addr - h.first) % h.stride ||
                !h.used[index]) return {};
            h.used[index] = false;
            h.free.push_back(addr);
        }
        if (!pending.emplace(base, std::move(h)).second) return {};
    }
    if (!r.ok || !r.at_end()) return {};
    return [pending = std::move(pending)]() mutable {
        std::lock_guard lock(unit_mutex);
        units.swap(pending);
    };
}

HLE(coreinit, MEMCreateUnitHeapEx) {
    std::lock_guard lock(unit_mutex);
    uint32_t base = arg(c,0), size = arg(c,1), block = arg(c,2), align = arg(c,3);
    if (!base || !block || align < 4 || (align & (align-1))) return ret(c,0);
    uint64_t first = (uint64_t(base)+0x50+align-1) & ~uint64_t(align-1);
    uint64_t stride = (uint64_t(block)+align-1) & ~uint64_t(align-1);
    uint64_t end = uint64_t(base)+size;
    if (first+stride > end || end > 0x100000000ull) return ret(c,0);
    uint32_t n = (end-first)/stride;
    auto& h = units[base];
    h = {uint32_t(first), uint32_t(stride), n};
    h.used.resize(n);
    st32(base,0x554e5448); // UNTH
    st32(base+0x18,h.first);
    st32(base+0x1c,h.first+n*h.stride);
    while (n) h.free.push_back(first + --n * stride);
    ret(c,base);
}
HLE(coreinit, MEMCountFreeBlockForUnitHeap) {
    std::lock_guard lock(unit_mutex);
    auto i = units.find(arg(c,0));
    ret(c,i == units.end() ? 0 : i->second.free.size());
}
HLE(coreinit, MEMAllocFromUnitHeap) {
    std::lock_guard lock(unit_mutex);
    auto i = units.find(arg(c,0));
    if (i == units.end() || i->second.free.empty()) return ret(c,0);
    auto& h = i->second;
    uint32_t p = h.free.back();
    h.free.pop_back();
    h.used[(p-h.first)/h.stride] = true;
    ret(c,p);
}
HLE(coreinit, MEMFreeToUnitHeap) {
    std::lock_guard lock(unit_mutex);
    auto i = units.find(arg(c,0));
    if (i == units.end()) return;
    auto& h = i->second;
    uint32_t p = arg(c,1), delta = p-h.first, index = delta/h.stride;
    if (delta%h.stride || index >= h.count || !h.used[index]) return;
    h.used[index] = false;
    h.free.push_back(p);
}

#define FORWARD_FAST(op, name) \
    extern "C" void imp_coreinit_##name(Cpu*); \
    extern "C" void imp_coreinit_OSFastMutex_##op(Cpu* c) { imp_coreinit_##name(c); }
FORWARD_FAST(Init, OSInitMutex)
FORWARD_FAST(Lock, OSLockMutex)
FORWARD_FAST(Unlock, OSUnlockMutex)
HLE(coreinit, OSGetMainCoreId) { ret(c,1); }

HLE(h264, H264DECCheckMemSegmentation) {
    // The guest retries at the next 256 MiB boundary on a nonzero result.
    uint32_t remaining = 0x10000000u - (arg(c,0) & 0x0fffffffu);
    ret(c, arg(c,1) > remaining ? 1 : 0);
}
HLE(sndcore2, AXCheckVoiceOffsets) {
    uint32_t p = arg(c,0);
    if (!p) return ret(c,0);
    uint16_t fmt = ld16(p);
    uint32_t base = ld32(p+16), end = ld32(p+8);
    uint64_t bytes = fmt == 0 ? end/2 : fmt == 10 ? uint64_t(end)*2+1 : end;
    ret(c, (fmt == 0 || fmt == 10 || fmt == 25) && base &&
           ld32(p+12) <= end && (!ld16(p+2) || ld32(p+4) <= end) &&
           bytes < 0x10000000u - (base & 0x0fffffffu));
}

HLE(coreinit, OSGetMemBound) {
    uint32_t kind = arg(c,0);
    if (kind != 1 && kind != 2) return ret(c,0);
    st32(arg(c,1),kind == 1 ? mem::kMem1 : mem::kMem2Start);
    st32(arg(c,2),kind == 1 ? mem::kMem1Size : mem::kMem2End-mem::kMem2Start);
    ret(c,1);
}
HLE(coreinit, OSSwapAtomic64) {
    auto ptr = reinterpret_cast<uint64_t*>(mem::ptr(arg(c,0)));
    uint64_t value = uint64_t(arg(c,2))<<32 | arg(c,3);
    ret64(c,__builtin_bswap64(__atomic_exchange_n(ptr,__builtin_bswap64(value),__ATOMIC_SEQ_CST)));
}

HLE(coreinit, MCP_Open) { ret(c,1); }
HLE(coreinit, MCP_Close) { ret(c,0); }
HLE(coreinit, MCP_GetSysProdSettings) {
    uint32_t out = arg(c,1);
    if (!out || arg(c,0)!=1) return ret(c,-1);
    std::memset(mem::ptr(out),0,0x46);
    st8(out+3,4); // CNFP01 reads the European region at +3.
    ret(c,0);
}

// The CNFP01 fullscreen helper submits four vertices for either topology.
// Use its triangle strip path for the rectangle variant on this backend.
extern "C" void __real_imp_gx2_GX2DrawEx(Cpu*);
extern "C" void __wrap_imp_gx2_GX2DrawEx(Cpu* c) {
    if (c->lr == 0x02708b1c && arg(c,0) == 0x11 && arg(c,1) == 4) c->r[3] = 6;
    __real_imp_gx2_GX2DrawEx(c);
}

#include "../gx2/gx2_cmd.h"

// HiStencil is an optional hardware acceleration hint.
HLE(gx2, GX2InitHiStencilInfoRegs) { (void)c; }
HLE(gx2, GX2GetDisplayListWriteStatus) {
    ret(c, gx2::recording_display_list() ? 1 : 0);
}
HLE(gx2, GX2ConvertDepthBufferToTextureSurface) {
    const uint32_t src = arg(c,0), dst = arg(c,1);
    if (!src || !dst) return;
    // Snapshot the two GX2Surface descriptors just like GX2CopySurface.
    // GPU consumers follow in queue order, including inside display lists.
    constexpr unsigned words = 0x74 / 4;
    uint32_t packet[2 * (words + 2)];
    std::memcpy(packet, mem::ptr(src), 0x74);
    packet[words] = gx2::kDepthToTexture | ld32(src+0x74);
    packet[words+1] = ld32(src+0x78);
    std::memcpy(packet+words+2, mem::ptr(dst), 0x74);
    packet[2*words+2] = arg(c,2);
    packet[2*words+3] = arg(c,3);
    gx2::emit(gx2::OP_COPY_SURFACE, packet, 2 * (words + 2));
}

HLE(gx2, GX2SetCullOnlyControl) {
    // Same fill defaults as GX2SetPolygonControl, with front/back culling
    // and winding supplied by the game. Do not inherit a prior mesh's bias.
    const uint32_t mode = (2u << 5) | (2u << 8) | ((arg(c,0)&1) << 2)
                        | (arg(c,1)&1) | ((arg(c,2)&1) << 1);
    gx2::set_reg(0xa205, mode);
}
HLE(gx2, GX2SetPrimitiveRestartIndex) {
    gx2::set_reg(0xa103, arg(c,0));
}

// The prebuilt BFSHA lists contain big-endian PM4 SET_CONTEXT_REG
// packets. Feed the original GX2 command stream through its register API.
HLE(gx2, GX2PatchDisplayList) {
    uint32_t p = arg(c,0)+arg(c,2), type = arg(c,1), shader = arg(c,3);
    if ((ld32(p)&0xc000ff00u) != 0xc0006900u) return;
    if (type == 2 || type == 5) {
        uint32_t program = ld32(shader + (type == 2 ? 0xd4 : 0xa8));
        st32(p+8,program >> 8);
    }
}
extern "C" void imp_gx2_GX2CallDisplayList(Cpu*);
HLE(gx2, GX2CopyDisplayList) {
    uint32_t p = arg(c,0), size = arg(c,1);
    if (size < 4) return;
    if ((ld32(p)&0xc000ff00u) != 0xc0006900u) return imp_gx2_GX2CallDisplayList(c);
    while (size >= 8) {
        uint32_t header = ld32(p), count = (header >> 16)&0x3fff;
        uint32_t bytes = 8+4*count, reg = ld32(p+4);
        if (!header || header == 0x80000000) break;
        if (bytes <= size && (header&0xc000ff00u) == 0xc0006c00u) {
            // Control constants are outside the renderer's context register bank.
            p+=bytes;
            size-=bytes;
            continue;
        }
        if ((header&0xc000ff00u) != 0xc0006900u || bytes > size ||
            reg >= 0x400 || count > 0x400-reg) {
            TRACE("[gx2] unsupported display list packet %08x",header);
            break;
        }
        uint32_t values[0x400];
        for (uint32_t i=0;i<count;++i) values[i]=ld32(p+8+i*4);
        gx2::set_regs(0xa000+reg,values,count);
        p+=bytes;
        size-=bytes;
    }
}

#define AX_FORWARD(alias, target) \
    extern "C" void imp_snd_core_##target(Cpu*); \
    extern "C" void imp_sndcore2_##alias(Cpu* c) { imp_snd_core_##target(c); }
AX_FORWARD(AXInitWithParams, AXInit)
AX_FORWARD(AXAcquireVoice, AXAcquireVoiceEx)
AX_FORWARD(AXAcquireVoiceEx, AXAcquireVoiceEx)
AX_FORWARD(AXComputeLpfCoefs, AXComputeLpfCoefs)
AX_FORWARD(AXDecodeAdpcmData, AXDecodeAdpcmData)
AX_FORWARD(AXDeregisterAppFrameCallback, AXDeregisterAppFrameCallback)
AX_FORWARD(AXFreeVoice, AXFreeVoice)
AX_FORWARD(AXGetDeviceFinalMixCallback, AXGetDeviceFinalMixCallback)
AX_FORWARD(AXGetDeviceMode, AXGetDeviceMode)
AX_FORWARD(AXGetSwapProfile, AXGetSwapProfile)
AX_FORWARD(AXGetVoiceCurrentOffsetEx, AXGetVoiceCurrentOffsetEx)
AX_FORWARD(AXGetVoiceLoopCount, AXGetVoiceLoopCount)
AX_FORWARD(AXGetVoiceOffsets, AXGetVoiceOffsets)
AX_FORWARD(AXInitProfile, AXInitProfile)
AX_FORWARD(AXQuit, AXQuit)
AX_FORWARD(AXRegisterAppFrameCallback, AXRegisterAppFrameCallback)
AX_FORWARD(AXRegisterAuxCallback, AXRegisterAuxCallback)
AX_FORWARD(AXRegisterDeviceFinalMixCallback, AXRegisterDeviceFinalMixCallback)
AX_FORWARD(AXRmtAdvancePtr, AXRmtAdvancePtr)
AX_FORWARD(AXRmtGetSamples, AXRmtGetSamples)
AX_FORWARD(AXRmtGetSamplesLeft, AXRmtGetSamplesLeft)
AX_FORWARD(AXSetAuxReturnVolume, AXSetAuxReturnVolume)
AX_FORWARD(AXSetDRCVSMode, AXSetDRCVSMode)
AX_FORWARD(AXSetDefaultMixerSelect, AXSetDefaultMixerSelect)
AX_FORWARD(AXSetVoiceAdpcm, AXSetVoiceAdpcm)
AX_FORWARD(AXSetVoiceAdpcmLoop, AXSetVoiceAdpcmLoop)
AX_FORWARD(AXSetVoiceBiquad, AXSetVoiceBiquad)
AX_FORWARD(AXSetVoiceBiquadCoefs, AXSetVoiceBiquadCoefs)
AX_FORWARD(AXSetVoiceDeviceMix, AXSetVoiceDeviceMix)
AX_FORWARD(AXSetVoiceEndOffsetEx, AXSetVoiceEndOffsetEx)
AX_FORWARD(AXSetVoiceLoop, AXSetVoiceLoop)
AX_FORWARD(AXSetVoiceLoopOffsetEx, AXSetVoiceLoopOffsetEx)
AX_FORWARD(AXSetVoiceLpf, AXSetVoiceLpf)
AX_FORWARD(AXSetVoiceLpfCoefs, AXSetVoiceLpfCoefs)
AX_FORWARD(AXSetVoiceMixerSelect, AXSetVoiceMixerSelect)
AX_FORWARD(AXSetVoiceOffsets, AXSetVoiceOffsets)
AX_FORWARD(AXSetVoicePriority, AXSetVoicePriority)
AX_FORWARD(AXSetVoiceRmtIIR, AXSetVoiceRmtIIR)
AX_FORWARD(AXSetVoiceRmtIIRCoefs, AXSetVoiceRmtIIRCoefs)
AX_FORWARD(AXSetVoiceRmtOn, AXSetVoiceRmtOn)
AX_FORWARD(AXSetVoiceSrc, AXSetVoiceSrc)
AX_FORWARD(AXSetVoiceSrcRatio, AXSetVoiceSrcRatio)
AX_FORWARD(AXSetVoiceSrcType, AXSetVoiceSrcType)
AX_FORWARD(AXSetVoiceState, AXSetVoiceState)
AX_FORWARD(AXSetVoiceType, AXSetVoiceType)
AX_FORWARD(AXSetVoiceVe, AXSetVoiceVe)
AX_FORWARD(AXUserBegin, AXUserBegin)
AX_FORWARD(AXUserEnd, AXUserEnd)
AX_FORWARD(AXUserIsProtected, AXUserIsProtected)

HLE(gx2, GX2SetDepthOnlyControl) {
    gx2::set_reg(0xa200, (arg(c,0) ? 2u : 0u) | (arg(c,1) ? 4u : 0u) | ((arg(c,2)&7)<<4));
}
HLE(gx2, GX2SetStencilMaskReg) {
    uint32_t p = arg(c,0);
    uint32_t masks[] = {ld32(p),ld32(p+4)};
    gx2::set_regs(0xa10c,masks,2);
}
HLE(gx2, GX2SurfaceIsCompressed) {
    uint32_t format = arg(c,0)&0x3f;
    ret(c,format >= 0x31 && format <= 0x35);
}
HLE(gx2, GX2GetSurfaceSwizzle) { ret(c,(ld32(arg(c,0)+0x34)>>8)&7); }
HLE(gx2, GX2GetSystemTVScanMode) { ret(c,3); }
HLE(gx2, GX2GetSystemTVAspectRatio) { ret(c,1); }
HLE(gx2, GX2DebugTagUserStringVA) {
    if (arg(c,1) && (g_trace_hle || !pmcs::scan_ready.load(std::memory_order_relaxed))) {
        if (arg(c,2) && mem::read_cstr(arg(c,1)) == "draw scene:%s") {
            uint32_t va = arg(c,2);
            uint32_t name = ld32(ld32(va+8)+4*ld8(va));
            static thread_local std::unordered_map<std::string,bool> scenes;
            auto current = name ? mem::read_cstr(name) : "";
            if (current == "scene_menu_drc_2d") pmcs::menu_drawn = true;
            if (g_trace_hle && scenes.emplace(current,true).second) {
                TRACE("[scene] %s",current.c_str());
            }
            return;
        }
        static thread_local std::unordered_map<uint32_t,bool> seen;
        if (g_trace_hle && seen.emplace(arg(c,1),true).second) TRACE("[tag] %s",mem::read_cstr(arg(c,1)).c_str());
    }
}
HLE(gx2, GX2DebugTagUserString) { hle_impl_gx2_GX2DebugTagUserStringVA(c); }

#include "../pmcs_query.h"
HLE(gx2, GX2QueryBegin) {
    gx2::set_reg(pmcs::queryReg, arg(c,0)==0 ? arg(c,1) : 0);
}
HLE(gx2, GX2QueryEnd) {
    gx2::set_reg(pmcs::queryReg, 0);
}
HLE(gx2, GX2QueryGetOcclusionResult) {
    const auto address=arg(c,0), out=arg(c,1);
    std::lock_guard lock(pmcs::queryLock);
    auto result=pmcs::samples.find(address);
    if (!out || result==pmcs::samples.end()) return ret(c,0);
    st32(out,uint32_t(result->second>>32));
    st32(out+4,uint32_t(result->second));
    pmcs::samples.erase(result);
    ret(c,1);
}
