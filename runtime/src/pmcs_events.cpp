#include "runtime.h"
#include "pmcs_stage.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <atomic>
#include <cstring>
#include <chrono>
#include <thread>
#include <string_view>
#include "gfx/renderer.h"

extern "C" void f_02413944(Cpu*); // native X/Z projection used by item movement


namespace {
struct Battle {
    unsigned owner{};
    int start{}, before{}, bonus{};
    bool perfect{}, paid{};
};
Battle battle;
struct CardFlight {
    float x,y,z;
    unsigned data;
    uint64_t frame;
    bool rose{}, bonus{};
    float landingX{};
};
thread_local std::unordered_map<unsigned,CardFlight> flights;
struct Settlement {
    unsigned player{};
    int start{}, end{}, bonus{};
    uint64_t frame{};
    bool returned{}, transaction{};
} pending;

int coins() {
    const auto player=ld32(0x100b5f54);
    return player ? int(ld32(player+0xfc)) : 0;
}
}

extern "C" void pmcs_battle_start(Cpu*, unsigned owner) {
    pending={};
    battle={owner,coins()};
    LOG("[Kampf] Start | Muenzen %d",battle.start);
}
extern "C" void pmcs_battle_end(Cpu*, unsigned owner) {
    if (!battle.owner || owner!=battle.owner) return;
    const int end=coins();
    LOG("[Kampf] Ende | Muenzen %d -> %d (%+d) | Perfekt %s | Bonus %+d",
        battle.start,end,end-battle.start,battle.perfect?"ja":"nein",battle.bonus);
    pending={ld32(0x100b5f54),battle.start,end,battle.perfect?battle.bonus:0,render::frame_count()};
    battle={};
}

// Ordinary credits and debits always take precedence over a stale battle snapshot.
extern "C" void pmcs_wallet_change(Cpu* c, unsigned value) {
    if (!pending.player || c->r[3]!=pending.player || value==ld32(pending.player+0xfc)) return;
    pending.transaction=true;
    LOG("[Muenzen] Buchung beim Uebergang %u -> %u",ld32(pending.player+0xfc),value);
}
extern "C" void pmcs_wallet_snapshot(Cpu* c, unsigned player) {
    if (!pending.player || player!=pending.player) return;
    LOG("[Muenzen] Statuskopie %u -> %u | Frame %llu",ld32(player+0xfc),c->r[7],
        (unsigned long long)render::frame_count());
}

static bool verify_wallet(const char* stage) {
    if (!pending.player) return false;
    const auto frame=render::frame_count();
    if (pending.player!=ld32(0x100b5f54) || frame-pending.frame>600) {
        LOG("[Oberwelt] %s | Spielerwechsel oder Zeitlimit | Speicher %d",stage,coins());
        pending={};
        return false;
    }
    const int actual=coins();
    // Restore the balance only, without rerunning the reward/statistics callback.
    if (!pending.transaction && pending.bonus>0 && actual==pending.end-pending.bonus)
        st32(pending.player+0xfc,pending.end);
    else if (actual!=pending.end)
        pending.transaction=true;
    LOG("[Oberwelt] %s | Kampfende %d | Speicher %d | Korrektur %+d | verifiziert %d (%+d) | Frame %llu",
        stage,pending.end,actual,coins()-actual,coins(),coins()-pending.start,(unsigned long long)frame);
    return true;
}
extern "C" void pmcs_field_return(Cpu*, unsigned) {
    if (verify_wallet("FadeBtl -> Fld")) pending.returned=true;
}
extern "C" void pmcs_field_hud(Cpu*, unsigned hud) {
    if (!pending.player || !hud) return;
    // The field HUD can still tick underneath the closing battle fade.
    if (!pending.returned && render::frame_count()-pending.frame<90) return;
    if (!verify_wallet("Fld HUD")) return;
    const int shown=int(ld32(hud+0xc));
    if (pending.bonus>0 && !pending.transaction && coins()==pending.end && shown<coins())
        st32(hud+0xc,coins());
    LOG("[Oberwelt] Muenzen %d | Anzeige %d -> %u",coins(),shown,ld32(hud+0xc));
    pending={};
}
extern "C" void pmcs_perfect(Cpu*, unsigned perfect) {
    battle.perfect=perfect!=0;
}
extern "C" void pmcs_bonus_begin(Cpu*, unsigned) {
    battle.before=coins();
}
extern "C" void pmcs_bonus_end(Cpu*, unsigned amount) {
    const int delta=coins()-battle.before;
    battle.paid=true;
    battle.bonus+=delta;
    LOG("[Kampf] %s | vorgesehen %u | Muenzen %d -> %d (%+d)",
        battle.perfect?"PERFEKT":"Zusatzbonus",amount,battle.before,coins(),delta);
}
extern "C" int pmcs_bonus_paid(unsigned owner) {
    return battle.owner==owner && battle.paid;
}

extern "C" void pmcs_item(Cpu* c, unsigned item) {
    flights.erase(item); // item pool slots are recycled
    const unsigned params=c->r[31];
    // FromType_Block=1 (10076508). Use the resolved ID after random item
    // selection, leaving the spawn request and shared physics tables intact.
    if (ld32(params+0x2c)!=1) return;
    const auto data=ld32(item+0x9a4);
    if (!data || !ld32(data)) return;
    const auto id=mem::read_cstr(ld32(data));
    const float speed=ldf32(item+0x350);
    float adjusted=speed;
    if (id.starts_with("PNL_") && pmcs::bonusRoom.load()) {
        // The slot game can award up to five cards in one burst. The
        // random spawn X values can coincide, so reserve separate lanes.
        constexpr float lanes[]{0.f,-4.5f,4.5f,-9.f,9.f};
        const auto frame=render::frame_count();
        // Rewards spawn a few ticks apart, sometimes after the first apex.
        static thread_local uint64_t lastReward{};
        static thread_local unsigned lane{};
        if (frame-lastReward>30) lane=0;
        lastReward=frame;
        adjusted=0;
        stf32(item+0x350,0.f);
        flights[item]={float(ldf32(params+12)),float(ldf32(params+16)),float(ldf32(params+20)),
                       data,frame,false,true,lanes[lane++%std::size(lanes)]};
    } else if (id.starts_with("PNL_") && std::isfinite(speed)) {
        adjusted=std::copysign(std::max(.32f,std::abs(speed)*2.2f),speed);
        stf32(item+0x350,adjusted);
        Cpu move=*c;
        move.r[1]-=0x60;
        move.r[3]=item+0x288;
        move.r[4]=item+0x290;
        move.f[1].ps0=std::copysign(.25f,speed);
        move.f[2].ps0=ldf32(item+0x354);
        f_02413944(&move);
        flights[item]={float(ldf32(params+12)),float(ldf32(params+16)),float(ldf32(params+20)),data,render::frame_count()};
    }
    LOG("[Block] %s | Position %.2f %.2f %.2f | Tempo %.3f -> %.3f",id.c_str(),
        ldf32(item+0x288),ldf32(item+0x28c),ldf32(item+0x290),speed,adjusted);
}
// Immediately after the native vertical integrator, before collision and X/Z motion.
extern "C" void pmcs_card_step(Cpu* c, unsigned item) {
    const auto it=flights.find(item);
    if (it==flights.end()) return;
    auto& flight=it->second;
    if (render::frame_count()-flight.frame>240 || ld32(item+0x9a4)!=flight.data) {
        flights.erase(it);
        return;
    }
    const float y=ldf32(item+0x28c);
    if (c->f[1].ps0>y) {
        flight.rose=true;
        return;
    }
    if (!flight.rose || y<=flight.y) return;
    const float dx=ldf32(item+0x288)-flight.x, dz=ldf32(item+0x290)-flight.z;
    // A diagonal exit must clear at least one full side, including the card collider.
    constexpr float clearance=4.25f;
    const float distance=std::max(std::abs(dx),std::abs(dz));
    if (flight.bonus || distance<clearance) {
        const float scale=distance>.001f ? clearance/distance : 0.f;
        // The block row is centred at Z=0. Measure from its front
        // clearance, not the randomized spawn (already up to Z=10).
        // Adding the offset to the spawn can overshoot the floor.
        constexpr float landingZ=clearance+7.f;
        stf32(item+0x288,flight.bonus ? flight.landingX : flight.x+(scale ? dx*scale : clearance));
        stf32(item+0x290,flight.bonus ? landingZ : flight.z+dz*scale);
        const auto gravity=ld32(item+0x950);
        if (gravity && ldf32(gravity+4)>-.08f) stf32(gravity+4,-.08f);
        c->f[1].ps0=std::min(c->f[1].ps0,double(y-.08f));
        LOG("[Block] Scheitelpunkt | Abstand %.2f -> %.2f | Fall ab %.2f %.2f %.2f",
            distance,flight.bonus ? landingZ : clearance,ldf32(item+0x288),y,ldf32(item+0x290));
    }
    flights.erase(it);
}

extern "C" void pmcs_expired_item(Cpu*, unsigned handle) {
    LOG("[Item] GetPos | Handle %08X:%08X:%08X abgelaufen | Aufruf 02516868 | Frame %llu",
        ld32(handle),ld32(handle+4),ld32(handle+8),(unsigned long long)render::frame_count());
}
// All three BonusDoor panels are driven by the script's Mobj SetAnimeFrame.
// Keep the script and the hit test on the same clock. A Wii U swap interval
// is measured in 60 Hz ticks, independent of the desktop refresh rate.
extern "C" void imp_gx2_GX2SetSwapInterval(Cpu*);
namespace {
std::atomic<unsigned> doorObject{}, doorLease{};
std::atomic<uint64_t> doorUntil{};
unsigned requestedInterval=1;
bool pacingDoor=false;
}
extern "C" void pmcs_door_material(Cpu* c, unsigned object) {
    // SetTextureByMaterial: match the six face prefixes in as_mobj_bonusdoor.
    const auto mat=c->r[3];
    if (!object || !mat) return;
    const auto material=mem::read_cstr(mat);
    if (material.starts_with("Mt_Top_Front_") || material.starts_with("Mt_Top_Back_") ||
        material.starts_with("Mt_Center_Front_") || material.starts_with("Mt_Center_Back_") ||
        material.starts_with("Mt_Bottom_Front_") || material.starts_with("Mt_Bottom_Back_")) {
        doorObject.store(object);
        doorUntil.store(render::frame_count()+600);
    }
}
extern "C" void pmcs_door_animation(Cpu* c, unsigned object) {
    if (!object) return;
    // The object's inline name is the one returned by Mobj::GetName (024BB00C).
    const char* raw=(const char*)mem::ptr(object+0x1ec);
    const std::string_view name(raw,strnlen(raw,64));
    if (object!=doorObject.load() || render::frame_count()>doorUntil.load()) {
        if (name.find("Door_Bonus")==name.npos && name.find("BonusDoor")==name.npos &&
            name.find("bonus_door")==name.npos && name.find("bonusdoor")==name.npos) return;
    }
    // Ignore repeated writes of a stationary pose. Track the three indices separately.
    struct Track { unsigned object{},index{}; double value{}; };
    static thread_local Track tracks[16];
    const unsigned idx=c->r[30];
    auto& t=tracks[idx%16];
    const double value=c->f[31].ps0;
    if (t.object==object && t.index==idx && value!=t.value) doorLease.store(4);
    t={object,idx,value};
}
// CNFP01 expresses a normal 30 Hz update as two 60 Hz units. Never
// advance animation clocks by wall time spent loading a map.
extern "C" void pmcs_frame_delta(Cpu* c,unsigned) {
    c->f[12].ps0=2.0;
}
extern "C" void pmcs_swap_interval(Cpu* c,unsigned interval) {
    requestedInterval=interval;
    if (pacingDoor) c->r[3]=std::max(2u,interval);
}
extern "C" void pmcs_door_swap(Cpu* c,unsigned) {
    auto lease=doorLease.load();
    if (lease) doorLease.compare_exchange_strong(lease,lease-1);
    // The common 30 Hz wait also paces door rotations.
    if (pacingDoor==bool(lease)) return;
    pacingDoor=bool(lease);
    Cpu swap=*c;
    swap.r[3]=pacingDoor ? std::max(2u,requestedInterval) : requestedInterval;
    LOG("[Bonustuer] Rotation %s | GX2-Intervall %u -> %u | Frame %llu",
        pacingDoor?"aktiv (30 Hz)":"beendet",pacingDoor?requestedInterval:std::max(2u,requestedInterval),swap.r[3],(unsigned long long)render::frame_count());
    imp_gx2_GX2SetSwapInterval(&swap);
}

extern "C" void pmcs_hint(Cpu*, unsigned value) {
    LOG("[Plus] Hinweise = %u",value);
}
extern "C" void pmcs_controls(Cpu*, unsigned value) {
    LOG("[Plus] Kampfsteuerung = %u",value);
}
