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

// Port Prisma uses the hand in mode 5, distinct from TwistShop and combat.
// Only the game thread resolves card addresses. VPAD publishes edges/axes.
namespace sell {
using namespace input;
constexpr unsigned mask=kLeft|kRight|kUp|kDown|kL|kR|kA|kB|kY|kX|kPlus;
std::atomic<uint64_t> live{};
std::atomic<unsigned> edges{}, axis{};
std::atomic<bool> touched{};
unsigned owner{}, upper{}, take{}, previous{};
uint64_t next{};
struct Hand {
    unsigned h, cards, placed;
    int count, total;
    explicit Hand(unsigned hand):h(hand),cards(ld32(h+4)),placed(ld32(h+0x24)),
        count(size(cards,ld32(h+8))),total(size(placed,ld32(h+0x28))) {}
    static int size(unsigned start,unsigned end) {
        return start && end>=start && (end-start)%4==0 && end-start<=99*4 ? int((end-start)/4) : 0;
    }
    unsigned card(int i) const { return i>=0 && i<count ? ld32(cards+4*i) : 0; }
    unsigned top(int i) const { return i>=0 && i<total ? ld32(placed+4*i) : 0; }
    int index(unsigned p) const {
        for(int i=0;p && i<count;i++) if(card(i)==p) return i;
        return -1;
    }
    int slot(unsigned p) const {
        for(int i=0;p && i<total;i++) if(top(i)==p) return i;
        return -1;
    }
    bool bottom(int i) const {
        const unsigned p=card(i);
        return p && !ld32(p+0x120) && ld32(p+0xf4)==0xffffffffu;
    }
    void select(Cpu* c,int i) const {
        if(!bottom(i)) return;
        Cpu sub=*c;
        sub.r[1]-=0x60;
        sub.r[3]=h; sub.r[4]=i; sub.r[5]=1;
        sub.pc=0x024274C0; // select, then scroll/reflow using the guest hand
        ppc_dispatch(&sub);
        stf32(h+0xbc,0.f);
    }
};
}

// The gallery shares the shop's hand and VPAD capture. Only one panel
// owns it at a time. Never carry a trigger over a load or panel change.
namespace {
std::atomic<unsigned> gallery{};
void clear_hand_input() {
    sell::edges=0; sell::axis=0; sell::touched=false;
    sell::previous=0; sell::next=0;
}
}
void pmcs::reset_shop_input() {
    gallery=0; until=0; sell::live=0; presses=0; direction=0; focus=-1;
    sell::owner=sell::upper=sell::take=0;
    clear_hand_input();
}

extern "C" void pmcs_museum_state(Cpu*,unsigned panel) {
    const unsigned state=ld32(panel+0x38);
    const auto frame=render::frame_count();
    if(state!=0x19a && state!=0x19b) {
        if(gallery.exchange(0)) { sell::live=0; clear_hand_input(); }
        return;
    }
    const unsigned hand=ld32(panel+0x70);
    if(!hand) return;
    if(gallery.exchange(hand)!=hand || sell::live.load()<frame) clear_hand_input();
    sell::live=frame+2;
}

extern "C" void pmcs_museum_select(Cpu* c,unsigned panel) {
    using namespace sell;
    const unsigned h=ld32(panel+0x70), keys=edges.exchange(0);
    if(!h || gallery.load()!=h || touched.exchange(false)) return;
    if(keys&kB) {
        if(ld32(h+0x138)==~0u) c->r[24]|=0x200;
        return;
    }
    if(ld8(h+0x6c) || ld32(h+0x138)!=~0u || ld8(h+0x273)) return;
    Hand row(h);
    const int i=int(ld32(h+0x5c));
    if((keys&kA) && row.bottom(i)) {
        // Only stage an index accepted by the game's card eligibility test.
        Cpu sub=*c;
        sub.r[1]-=0x60; sub.r[3]=h; sub.pc=0x0242C0B8;
        ppc_dispatch(&sub);
        if(ld32(h+0x58)==unsigned(i)) {
            st32(h+0x58,~0u);
            st32(h+0x138,i);
            st8(row.card(i)+0x11f,1);
        }
        return;
    }
    const auto frame=render::frame_count();
    const unsigned dir=(axis.load()|keys)&(kLeft|kRight|kL|kR);
    const bool changed=previous!=dir;
    previous=dir;
    if(!dir || (!changed && frame<next && !(keys&dir))) return;
    const bool fast=dir&(kL|kR);
    next=frame+(changed?12:fast?3:6);
    const int step=dir&(kLeft|kL)?-1:1;
    int target=i,left=fast?5:1;
    for(int j=i+step;j>=0 && j<row.count;j+=step) {
        if(!row.bottom(j)) continue;
        target=j;
        if(!--left) break;
    }
    if(target!=i) row.select(c,target);
}

extern "C" void pmcs_museum_frame(Cpu*,unsigned panel) {
    using namespace sell;
    const unsigned h=ld32(panel+0x70), keys=edges.exchange(0);
    if(!h || gallery.load()!=h || touched.exchange(false)) return;
    previous=0;
    const unsigned i=ld32(panel+0x13c);
    const Hand row(h);
    if(i>=unsigned(row.count) || i!=ld32(h+0x138) || !row.card(i)) return;
    if(keys&kB) {
        // 025FA2B4 returns the card and clears both layout flags.
        st32(h+0x58,~0u);
        st32(h+0x138,~0u);
    } else if(keys&kA) {
        // Native completed drop. The gallery applies ink and inventory
        // changes in 019C using the selected card at panel+140.
        st32(panel+0x140,i);
        st8(row.card(i)+0x11f,1);
        st32(h+0x58,i);
    }
}

bool pmcs::sell_input(unsigned status,bool touch) {
    using namespace sell;
    const auto limit=live.load();
    if(!limit || render::frame_count()>limit) return false;
    if(touch) {
        touched=true; edges=0; axis=0;
        return true;
    }
    unsigned held=ld32(status);
    unsigned dir=held&(kL|kR);
    if(!dir) dir=held&(kLeft|kRight|kUp|kDown);
    const float x=ldf32(status+12), y=ldf32(status+16);
    if(!dir && std::max(std::abs(x),std::abs(y))>.52f)
        dir=std::abs(x)>std::abs(y) ? (x>0?kRight:kLeft) : (y>0?kUp:kDown);
    axis=dir;
    edges.fetch_or(ld32(status+4)&mask);
    for(unsigned off:{0u,4u,8u}) st32(status+off,ld32(status+off)&~(mask|0x78000000u));
    stf32(status+12,0); stf32(status+16,0);
    return true;
}

extern "C" void pmcs_sell_state(Cpu*,unsigned shop) {
    using namespace sell;
    const auto frame=render::frame_count();
    if(gallery.load() && frame<=live.load()) return;
    const unsigned state=ld32(shop+0x38);
    const unsigned hand=(state==13 || state==14) ? ld32(shop+0x58) : 0;
    if(!hand || owner!=hand || frame>live.load()+1) {
        upper=take=previous=0; next=0;
        edges=0; axis=0; touched=false;
    }
    owner=hand;
    live=hand ? frame+3 : 0;
    if(state!=14) { edges=0; previous=0; }
}

// After guest touch processing, before the state-14 button dispatch.
extern "C" void pmcs_sell_tick(Cpu* c,unsigned shop) {
    using namespace sell;
    using namespace input;
    take=0;
    const unsigned keys=edges.exchange(0);
    if(touched.exchange(false)) { upper=previous=0; return; }
    if(!owner || owner!=ld32(shop+0x58) || ld32(owner+0x68)!=5 || ld8(owner+0x273)) return;
    Hand row(owner);
    if(!row.count) return;
    const auto drc=ld32(shop+0x54);
    if(!drc || (ld32(drc+0xdc)&0xf8) || ld32(owner+0x58)!=0xffffffffu) return;
    // The guest B branch clears the entire tray. Use its single-card
    // removal path instead, leaving the actual sale and coins to the game.
    c->r[27]&=~0x200u;
    int slot=row.slot(upper);
    if(slot<0) upper=0;
    int i=int(ld32(owner+0x5c));
    if(!upper && !row.bottom(i)) {
        // Stay near the just-placed card, even at the end of the strip.
        const int from=std::clamp(i,0,row.count-1);
        int target=-1;
        for(int d=0;d<row.count && target<0;++d) {
            if(row.bottom(from+d)) target=from+d;
            else if(row.bottom(from-d)) target=from-d;
        }
        if(target>=0) row.select(c,i=target);
        else if(row.total) upper=row.top(slot=row.total-1);
    }
    auto event=[&](unsigned bit) {
        if(!(ld32(drc+0xe0)&bit)) st32(drc+0xdc,ld32(drc+0xdc)|bit);
    };
    if(keys&kB || ((keys&kA) && upper)) {
        if(!row.total) event(0x10);
        else {
            if(slot<0) slot=row.total-1;
            take=row.top(slot);
            if(upper) upper=row.total>1 ? row.top(slot ? slot-1 : 1) : 0;
        }
        return;
    }
    if(keys&(kX|kPlus)) { if(row.total) event(0x20); return; }
    if(keys&kY) { event(0x80); return; }
    if(keys&kA) {
        if(row.bottom(i)) {
            Cpu sub=*c;
            sub.r[1]-=0x60; sub.r[3]=owner; sub.pc=0x0242C0B8;
            ppc_dispatch(&sub); // original lock, capacity and sellability checks
        }
        return;
    }
    const unsigned dir=(keys&(kL|kR|kUp|kDown|kLeft|kRight)) | axis.load();
    const auto frame=render::frame_count();
    if(!dir) { previous=0; return; }
    if(dir==previous && frame<next && !(keys&dir)) return;
    next=frame+(dir==previous ? 5 : 15); previous=dir;
    if(dir&kUp) {
        if(!upper && row.total) upper=row.top(std::clamp(i,0,row.total-1));
        return;
    }
    if(dir&kDown) { if(row.bottom(i)) upper=0; return; }
    const int step=dir&(kL|kLeft) ? -1 : 1;
    int n=dir&(kL|kR) ? 7 : 1;
    if(upper) upper=row.top(std::clamp(slot+step*n,0,row.total-1));
    else {
        int target=i;
        for(int j=i+step;j>=0 && j<row.count && n;j+=step)
            if(row.bottom(j)) { target=j; --n; }
        if(target!=i) row.select(c,target);
    }
}

// 0262401C normally finds a tapped card. Supply its index for exactly
// one update so 0242D304 and the original transitions handle the removal.
extern "C" void pmcs_sell_take(Cpu* c,unsigned shop) {
    using namespace sell;
    if(!take || !owner || ld32(shop+0x58)!=owner) return;
    Hand row(owner);
    const int i=row.index(take);
    if(i>=0 && row.slot(take)>=0 && ld32(take+0x120)==1) c->r[3]=i;
    take=0;
}

// Point CurSell and its price child at the placed card's animated transform.
// Do not change the lower hand's scroll position or selection for this.
extern "C" int pmcs_sell_above(unsigned hand,unsigned card) {
    return sell::upper && hand==sell::owner && card==sell::upper && ld32(card+0x120)==1;
}
extern "C" void pmcs_sell_cursor(Cpu* c,unsigned hand) {
    if(!sell::upper || hand!=sell::owner) return;
    const int i=sell::Hand(hand).index(sell::upper);
    if(i>=0) c->r[4]=i;
}

// Extend only the shop's localized UTF-16 scratch strings, before both
// measurement and shadow generation. The original pTxt panes own animation.
extern "C" void pmcs_sell_label(Cpu* c,unsigned label) {
    const bool sort=label==0x10090c28;
    if(!sort && label!=0x10090bbc) return;
    const unsigned p=c->r[1]+0x28, len=c->r[3], prefix=sort ? 2 : 6;
    if(!len || len>=128-prefix || ld16(p+2*len)) return;
    for(int j=int(len);j>=0;--j) st16(p+2*(j+prefix),ld16(p+2*j));
    // 02633B0C keeps the font selector in r31. Both Sell panes pass
    // 1 (popL, no button CMAP); use Sort's 0 (pop) before measuring.
    c->r[31]=0;
    if(sort) st16(p,0xe003);
    else {
        st16(p,0xe045); // Plus
        st16(p+2,' ');
        st16(p+4,'/');
        st16(p+6,' ');
        st16(p+8,0xe002); // X
    }
    st16(p+2*(prefix-1),' ');
    c->r[3]=len+prefix;
    c->f[29].ps0=sort ? 152.f : 208.f; // native width limiter, before pane scale
}
