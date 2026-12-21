#include "runtime.h"
#include "pmcs_stage.h"
#include "gfx/renderer.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <atomic>
#include <string_view>

extern "C" void f_0226DC58(Cpu*); // resolve and validate ItemHandle generation
extern "C" void f_0225A624(Cpu*); // active field representation of the item
extern "C" void f_02261C80(Cpu*); // field item hide, including model flag 0x04000000

namespace {
struct Twist {
    std::array<uint32_t,3> handle{};
    uint64_t frame{};
    bool active{};
};
thread_local Twist twist;
// ShowAll_System can run between the flash and deletion. Match both address
// and generation so a new pickup in a recycled slot remains visible.
std::atomic<uint64_t> squeezing{}, converted{};
std::array<std::atomic<unsigned>,7> hiddenModels{};
std::atomic<uint64_t> thingKey{}, assetKey{};

bool in_heap(unsigned p, unsigned size) {
    return p>=mem::kMem2Start && p<=mem::kMem2End-size;
}

// Only the field object family can match. Battle models and reward cards
// may have the same item name, but must remain visible.
uint64_t thing_key(std::string_view name, bool item) {
    name.remove_prefix(name.find_last_of("/\\")+1);
    if (name.starts_with("TWIST_REAL_")) name.remove_prefix(11);
    else if (!item && name.starts_with("TWIST_ROBJ_")) name.remove_prefix(11);
    else if (!item && name.starts_with("ROBJ_")) name.remove_prefix(5);
    else return 0;
    // Both ROBJ_X.EUR_de.bfres.lz and TWIST_ROBJ_X.bfres refer
    // to the same field item. Never match BTL_ROBJ or card paths.
    if (!item) name=name.substr(0,name.find('.'));
    if (name.empty()) return 0;
    uint64_t key=14695981039346656037ull;
    for (unsigned char ch:name) {
        if (ch=='_') continue;
        if (ch>='a' && ch<='z') ch-='a'-'A';
        key=(key^ch)*1099511628211ull;
    }
    return key;
}

uint64_t field_asset(unsigned modelPtr) {
    if (!in_heap(modelPtr,0x2c)) return 0;
    const auto config=ld32(modelPtr+0x28);
    if (!in_heap(config,4)) return 0;
    const auto resource=ld32(config);
    if (!in_heap(resource,8+192)) return 0;
    const auto path=resource+8; // inline Graphics/... path, not a pointer
    const char* text=reinterpret_cast<const char*>(mem::ptr(path));
    const auto end=static_cast<const char*>(memchr(text,0,192));
    return end ? thing_key({text,size_t(end-text)},false) : 0;
}
std::atomic<uint64_t> until{};
std::atomic<unsigned> field{};
thread_local unsigned model{};
uint64_t identity(unsigned item) {
    return (uint64_t(item)<<32) | twist.handle[2];
}

std::array<uint32_t,3> item_handle(uint32_t p) {
    return {ld32(p),ld32(p+4),ld32(p+8)};
}

void hide_twist(Cpu* c, const char* reason) {
    twist.active=false;
    // Keep the interrupted script's registers and outgoing arguments intact.
    // Use a private guest stack frame for the handle and the native calls.
    Cpu hide=*c;
    hide.r[1]-=0x60;
    hide.r[3]=hide.r[1]+0x40;
    for(unsigned i=0;i<3;i++) st32(hide.r[3]+4*i,twist.handle[i]);
    f_0226DC58(&hide);
    if(hide.r[3] && identity(hide.r[3])==squeezing.load()) {
        const unsigned item=hide.r[3];
        // Follow the same representation selection as 0254BAC4..0254BACC.
        f_0225A624(&hide);
        const auto owner=hide.r[3];
        const unsigned slots=in_heap(owner,0x9c) ? ld32(owner+0x98) : 0;
        hide.r[3]=item;
        const auto data=ld32(item+0x9a4);
        thingKey.store(data && ld32(data) ? thing_key(mem::read_cstr(ld32(data)),true) : 0);
        assetKey.store(field_asset(model));
        // f_021C8918 returns just the first occupied slot. Cull all six
        // in every submission list, including meshes unaffected by ShowAll.
        unsigned count=0;
        bool modelInSlots=false;
        for (unsigned i=0;i<6;++i) {
            unsigned ptr=in_heap(slots,24) ? ld32(slots+4*i) : 0;
            if (ptr==model) modelInSlots=true;
            hiddenModels[i].store(ptr);
            if (ptr) ++count;
        }
        hiddenModels[6].store(modelInSlots ? 0 : model);
        if (!modelInSlots && model) ++count;
        field.store(pmcs::fieldGeneration.load());
        until.store(UINT64_MAX);
        converted.store(identity(item));
        f_02261C80(&hide);
        LOG("[Dings] Ausgequetscht | %s | Modell %08X gesperrt (%u Slots) | ID %u | Frame %llu",
            reason,model,count,twist.handle[2],(unsigned long long)render::frame_count());
    }
}
}

// Only UpdateTwistItemWhiten feeds this handle. Ordinary pickups and the
// card awarded by the script have separate handles.
extern "C" void pmcs_twist_track(Cpu*, unsigned handle) {
    twist={item_handle(handle),render::frame_count(),true};
}

extern "C" void pmcs_twist_resolved(Cpu*, unsigned item) {
    if (!item) return;
    const auto id=identity(item);
    if (squeezing.exchange(id)!=id || (converted.load() && field.load()!=pmcs::fieldGeneration.load())) {
        model=0;
        until.store(0);
        converted.store(0);
        const auto data=ld32(item+0x9a4);
        LOG("[Dings] Erhalten, Ausquetschen gestartet (ID %u, %s)",unsigned(id),
            data && ld32(data) ? mem::read_cstr(ld32(data)).c_str() : "?");
    }
    if (converted.load()==id) twist.active=false;
}

extern "C" int pmcs_twist_hidden(Cpu* c, unsigned item) {
    if (!item || !squeezing.load()) return 0;
    const auto id=squeezing.load();
    if (item!=unsigned(id>>32)) return 0;
    if (converted.load()==id) return field.load()==pmcs::fieldGeneration.load() && render::frame_count()<=until.load();
    if (c->lr==0x0254A6DC && twist.active && twist.handle[2]==unsigned(id)) {
        hide_twist(c,"ShowAll");
        return converted.load()==id;
    }
    return 0;
}

extern "C" void pmcs_twist_model(Cpu*, unsigned ptr) {
    if (twist.active) model=ptr;
}

extern "C" int pmcs_twist_cull(unsigned ptr) {
    const auto id=converted.load(std::memory_order_acquire);
    if (!ptr || !id || field.load()!=pmcs::fieldGeneration.load()) return 0;
    const auto end=until.load();
    if (end!=UINT64_MAX && render::frame_count()>end) return 0;
    for (auto& slot:hiddenModels)
        if (slot.load(std::memory_order_relaxed)==ptr) return 1;
    // The full-size pedestal instance can be a separate actor.
    const auto key=field_asset(ptr);
    return key && (key==thingKey.load() || key==assetKey.load());
}

extern "C" void pmcs_twist_jingle(Cpu* c, unsigned label) {
    if (!twist.active || !label || render::frame_count()-twist.frame>120) return;
    if (mem::read_cstr(label)=="FF_ItemGet") hide_twist(c,"FF_ItemGet");
}

extern "C" void pmcs_twist_effect(Cpu* c, unsigned label) {
    if(!twist.active || !label) return;
    if(render::frame_count()-twist.frame>120) {
        twist.active=false;
        return;
    }
    // Hide before the conversion flash is submitted. The script still owns
    // deletion, which can run one update later.
    if(ld32(label)==0x464c445f) {
        const auto effect=mem::read_cstr(label);
        if(effect=="FLD_Twist_Change" || effect=="FLD_Twist_FLT_Change" || effect=="FLD_ITEM_Robj_Get")
            hide_twist(c,effect.c_str());
    }
}

extern "C" void pmcs_twist_delete(Cpu* c, unsigned handle) {
    if (!squeezing.load() || twist.handle!=item_handle(handle)) return;
    if (twist.active) hide_twist(c,"Delete");
    // Deletion retires the handle. Only queued draw passes can still refer to the mesh.
    if (converted.load()) {
        until.store(render::frame_count()+2);
        LOG("[Dings] Objekt entfernt | ID %u | Frame %llu",twist.handle[2],(unsigned long long)render::frame_count());
    }
    squeezing.store(0);
}

extern "C" void pmcs_twist_drop(Cpu* c, unsigned emitter) {
    // CNFP01 Common.ptcl: the name table for each FLD_Twist_*_Paint0N
    // contains Paint01, Paint02, kira, Paint_After in that order. +38 is
    // the string offset, +3c its relocated address (026CD390-026CD3A4).
    const auto offset=ld32(emitter+0x38);
    if(offset<0x4156 || offset>=0x487e) return;
    const auto addr=ld32(emitter+0x3c);
    if(addr<mem::kMem2Start+64 || addr>=mem::kMem2End-12) return;
    const char* name=reinterpret_cast<const char*>(mem::ptr(addr));
    if(std::string_view(name,5)!="Paint") return;
    const char* first=name;
    if(name[5]=='_') first-=21; // Paint01\0Paint02\0kira\0
    else if(name[6]=='2') first-=8;
    else if(name[6]!='1') return;
    if(first[-1]!=0) return;
    const char* set=first-1;
    while(set>first-33 && set[-1]) --set;
    const std::string_view label(set,first-1-set);
    if(!label.starts_with("FLD_Twist_") || label.size()<17 ||
       !label.substr(0,label.size()-1).ends_with("_Paint0") ||
       label.back()<'1' || label.back()>'4') return;

    // Both the embedded palette and SetRandomColor write the particle's
    // primary RGB here. Leave alpha, lighting and the secondary color alone.
    const uint32_t rgb=c->r[30]+0x78;
    const float r=ldf32(rgb),g=ldf32(rgb+4),b=ldf32(rgb+8);
    if(std::max({r,g,b})-std::min({r,g,b})>.10f) return;
    constexpr float colors[][3]={{1.f,.025f,.012f},{.012f,.16f,1.f},{1.f,.78f,.008f}};
    const auto& color=colors[(ld32(c->r[29]+0xe8)>>16)%3];
    for(int i=0;i<3;++i) stf32(rgb+4*i,color[i]);
}
