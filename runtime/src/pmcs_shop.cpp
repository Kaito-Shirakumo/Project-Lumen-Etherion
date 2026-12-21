#include "runtime.h"
#include "gfx/renderer.h"
#include "input.h"
#include "pmcs_controls.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace {
constexpr int back=10, firstTab=11;
constexpr unsigned list=41, confirm=51;
std::atomic<uint64_t> until{};
std::atomic<unsigned> mode{}, presses{}, direction{};
std::atomic<int> focus{-1};

bool active(uint64_t frame) {
    auto limit=until.load();
    return limit && frame<=limit;
}

int move(int slot, unsigned dir, int count, int pages, int page) {
    using namespace input;
    if (slot>=back) {
        if (dir==kLeft && slot>back) return slot-1;
        if (dir==kRight && slot<back+pages) return slot+1;
        if (dir==kDown && count) return slot==back || count==1 ? 0 : 1;
    } else {
        if (dir==kLeft && (slot&1)) return slot-1;
        if (dir==kRight && !(slot&1) && slot+1<count) return slot+1;
        if (dir==kUp) return slot>=2 ? slot-2 : slot ? firstTab+page : back;
        if (dir==kDown && slot+2<count) return slot+2;
    }
    return slot;
}
}

bool pmcs::shop_input(unsigned status) {
    using namespace input;
    if (!active(render::frame_count())) return false;
    for (unsigned off : {0x52u,0x5au,0x62u}) st16(status+off+4,0);
    const auto state=mode.load();
    if (state!=list && state!=confirm) return true;
    const unsigned held=ld32(status), pressed=ld32(status+4);
    unsigned dir=held & (kLeft|kRight|kUp|kDown);
    const float x=ldf32(status+12), y=ldf32(status+16);
    if (!dir && std::max(std::abs(x),std::abs(y))>.52f)
        dir=std::abs(x)>std::abs(y) ? (x>0?kRight:kLeft) : (y>0?kUp:kDown);
    direction.store(dir & (~dir+1u));
    presses.fetch_or(pressed & (kA|kB|kZL|kZR));
    // The guest also polls A directly for the last previewed item.
    for (unsigned off : {0u,4u,8u}) st32(status+off,ld32(status+off)&~(kA|kB));
    return true;
}

// CNFP01 TwistShop, immediately before dispatching the current UI state.
// Feed the same one-tick button events as the layout, respecting disabled bits.
extern "C" void pmcs_twist_shop(Cpu*, unsigned shop) {
    using namespace input;
    static int slot=0;
    static unsigned previous=0;
    static uint64_t repeat=0;
    const auto frame=render::frame_count();
    const unsigned state=ld32(shop+0x38);
    if (!active(frame) || state<30 || state>=90) {
        slot=0;
        presses.store(0);
        direction.store(0);
    }
    until.store(state>=30 && state<=91 ? frame+3 : 0);
    const auto old=mode.exchange(state);
    if (state!=old && state==confirm) LOG("[Dings-Laden] Kaufansicht | Feld %d",slot+1);
    if (state!=old && state==list) LOG("[Dings-Laden] Uebersicht | Seite %u",ld32(shop+0xfc)+1);
    const unsigned keys=presses.exchange(0);
    if (state!=list) {
        previous=0;
        focus.store(-1);
        if (state==confirm && old==confirm) {
            unsigned tv=ld32(shop+0x54);
            unsigned event=(keys&kB) ? 0x200 : (keys&kA) ? 0x100 : 0;
            event &= ~ld32(tv+0xe0);
            if (event) LOG("[Dings-Laden] %s",event==0x100?"Kauf angefordert":"Zurueck");
            st32(tv+0xdc,event);
        }
        return;
    }
    const unsigned drc=ld32(shop+0x58), buttons=ld32(shop+0xd8);
    const unsigned items=ld32(shop+0x104);
    const int total=std::min(30u,(ld32(shop+0x108)-items)/4);
    const int pages=(total+9)/10, page=ld32(shop+0xfc);
    const int count=std::min(std::clamp(total-page*10,0,10),int((ld32(shop+0xdc)-buttons)/4));
    if (slot<back && slot>=count) slot=count ? count-1 : back;
    if (slot>back+pages) slot=back;
    const unsigned dir=direction.load();
    if (dir && (dir!=previous || frame>=repeat)) {
        slot=move(slot,dir,count,pages,page);
        repeat=frame+(dir==previous ? 5 : 16);
    }
    previous=dir;
    unsigned event=0;
    const auto triggers=keys&(kZL|kZR);
    if (keys&kB) event=2;
    else if (pages>1 && (triggers==kZL || triggers==kZR)) {
        int target=(page+pages+(triggers==kZL?-1:1))%pages;
        event=16u<<target;
        if (slot>=firstTab) slot=firstTab+target;
    } else if (keys&kA) {
        if (slot==back) event=2;
        else if (slot>=firstTab) event=16u<<(slot-firstTab);
        else {
            const unsigned item=ld32(items+4*(page*10+slot));
            const unsigned button=ld32(buttons+4*slot);
            if (ld32(shop+0x110)==item && !(ld32(drc+0xe0)&1)) event=1;
            else if (!(ld32(button+0xe0)&1)) st32(button+0xdc,1);
        }
    }
    st32(drc+0xdc,event & ~ld32(drc+0xe0));
    focus.store(event==2 ? -1 : slot);
}

bool pmcs::shop_focus(float& x,float& y,float& width,float& height) {
    const int slot=focus.load();
    if (slot<0 || !active(render::frame_count())) return false;
    // TwistLayoutDRC, relative to the 1280x720 canvas. List origin is (640,406).
    if (slot<back) {
        x=360.f+560.f*(slot%2); y=200.f+100.f*(slot/2);
        width=548; height=96;
    } else {
        x=slot==back ? 148.f : 1050.f+86.f*(slot-firstTab);
        y=52; width=slot==back ? 244 : 80; height=80;
    }
    return true;
}
