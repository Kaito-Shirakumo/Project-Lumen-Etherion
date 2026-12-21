#include "runtime.h"
#include "input.h"
#include "gfx/renderer.h"
#include "overlay/hostui.h"
#include "pmcs_controls.h"
#include <atomic>
#include <algorithm>
#include <cmath>

namespace pmcs {
static std::atomic<int> selected{-1};
int menu_key() {
    int current = selected.load();
    if (current >= 0) return current;
    std::string value;
    const int initial = hostui::get("pmcsMenuDoubleTap",value) && value.size()==1 &&
        value[0]>='0' && value[0]<='4' ? value[0]-'0' : 0;
    selected.compare_exchange_strong(current,initial);
    return selected.load();
}
void set_menu_key(int key) {
    if (key<0 || key>4) return;
    selected.store(key);
    hostui::set("pmcsMenuDoubleTap",std::to_string(key));
}
}

// TraceMain is the guest's interactive scissors state. Expire the
// input when the guest stops ticking it, including on scene changes.
static std::atomic<uint64_t> traceUntil{}, menuUntil{};
static std::atomic<uint32_t> scissors{};
static uint32_t pack(float x,float y) {
    return 0x80000000u | (uint32_t(y)<<12) | uint32_t(x);
}
extern "C" void pmcs_trace_tick(unsigned self) {
    // TraceMain state 2 waits for contact, 3 traces the polygon.
    // 02312D3C and 023131EC store the current point in DRC pixels.
    const auto state=ld32(self+12);
    if (state!=2 && state!=3) {
        traceUntil.store(0);
        scissors.store(0);
        return;
    }
    const float x=ldf32(self+0xc2c), y=ldf32(self+0xc30);
    if (x>=0 && x<=1280 && y>=0 && y<=720)
        scissors.store(pack(std::min(x,1279.f),std::min(y,719.f)));
    const auto frame=render::frame_count();
    if (traceUntil.exchange(frame+3)<frame) TRACE("[pmcs] scissors active at %.1f %.1f",x,y);
}

static std::atomic<uint64_t> menuSession{}, worldReady{}, worldPress{};
static std::atomic<bool> worldMenu{};

// Only the interactive world-map state polls the menu button at 0265D934.
// Join its normal success branch, which pauses movement and owns menu exit.
extern "C" void pmcs_world_request(Cpu* c, unsigned) {
    const auto frame=render::frame_count();
    worldReady.store(frame+2);
    const auto until=worldPress.exchange(0);
    if (until && frame<=until) c->r[3]=1;
}
extern "C" void pmcs_world_open(Cpu*, unsigned) {
    worldReady.store(0);
    worldMenu.store(true);
    menuSession.store(render::frame_count()+90);
    LOG("[Plus] Weltkarte | Menue angefordert");
}
static std::atomic<int> shoulder{};
extern "C" int pmcs_menu_scroll() {
    static thread_local int previous=0;
    static thread_local uint64_t next=0;
    const int direction=shoulder.load();
    const auto frame=render::frame_count();
    const bool changed=direction!=previous;
    previous=direction;
    if(!direction || (!changed && frame<next)) return 0;
    next=frame+(changed ? 12 : 4);
    return direction;
}
static std::atomic<uint32_t> pointer{};
bool pmcs::cursor(float& x,float& y,bool& down) {
    const auto p=pointer.load();
    x=float(p&4095); y=float((p>>12)&4095); down=(p&0x40000000u)!=0;
    return p!=0;
}

namespace {
std::atomic<uint64_t> helpUntil{};
}
bool pmcs::help_visible() {
    const auto until=helpUntil.load();
    return until && render::frame_count()<=until;
}

// Manual is updated only while the help tab is active, including when
// reached by a native touch or shoulder button.
extern "C" void pmcs_manual_tick(Cpu*, unsigned page) {
    helpUntil.store(ld32(page+0x208)==0 ? render::frame_count()+1 : 0);
}

static bool help_tab_hit(float x,float y) {
    return y<92.f || (x<120.f && y<120.f); // X extends below the tabs
}

static void navigate(float& x,float& y,int dx,int dy) {
    constexpr int tabs[]={58,308,658,1010,1232};
    constexpr int cards[]={155,330,495,660,820,980,1140};
    constexpr int footer[]={150,640,1040};
    auto step=[&](auto& points) {
        int i=0, end=int(std::size(points))-1;
        for(int j=1;j<=end;++j)
            if(std::abs(x-points[j])<std::abs(x-points[i])) i=j;
        x=float(points[std::clamp(i+dx,0,end)]);
    };
    if (dy) y=y<100 ? (dy>0 ? 380 : 46) : y>605 ? (dy<0 ? 380 : 675) : (dy<0 ? 46 : 675);
    if(y<100) step(tabs);
    else if(y>605) step(footer);
    else step(cards);
}

// CNFP01 runs the field controller even behind Title and file selection.
// 024400C0 marks that preview before loading AD_Town. 022B5848 unloads
// the field before 02440C0C clears the preview flag.
enum class FieldMenu { Blocked, Ready, Open };
static FieldMenu field_menu() {
    const auto field=ld32(0x100b5eec);
    if (!field || ld8(field+0x68) || !ld8(field+0x54)) return FieldMenu::Blocked;
    switch (ld32(field+0x38)) {
        case 11: return FieldMenu::Ready; // interactive field update (022B3638)
        case 29: case 30: return FieldMenu::Open; // opening and running the menu
        default: return FieldMenu::Blocked;
    }
}

extern "C" int pmcs_menu_request() {
    const auto until = menuUntil.exchange(0);
    if (!until || render::frame_count() > until || field_menu()!=FieldMenu::Ready) return 0;
    menuSession.store(render::frame_count()+90);
    TRACE("[pmcs] field menu requested");
    return 1;
}

static void touch(uint32_t status,float x,float y) {
    for (uint32_t off : {0x52u,0x5au,0x62u}) {
        st16(status+off,uint16_t(92.f+std::ceil(3883.f*x/1280.f)));
        st16(status+off+2,uint16_t(3841.f-std::ceil(3694.f*y/720.f)));
        st16(status+off+4,1);
        st16(status+off+6,0);
    }
}

extern "C" void __real_imp_vpad_VPADRead(Cpu*);
extern "C" void __wrap_imp_vpad_VPADRead(Cpu* c) {
    const uint32_t status=arg(c,1);
    __real_imp_vpad_VPADRead(c);
    if (!status || c->r[3]!=1) return;
    constexpr uint32_t buttons[]={input::kPlus,input::kStickL,input::kStickR,input::kMinus,0};
    const auto button=buttons[pmcs::menu_key()];
    const auto frame = render::frame_count();
    const auto field=field_menu();
    if (field!=FieldMenu::Ready) menuUntil.store(0);
    const bool world=frame && frame<=worldReady.load() && field==FieldMenu::Blocked;
    if (!world) worldPress.store(0);
    if (field!=FieldMenu::Blocked) worldMenu.store(false);
    if (field!=FieldMenu::Open && !worldMenu.load()) menuSession.store(0);
    if (button) {
        if (ld32(status+4) & button) {
            if (field==FieldMenu::Ready) menuUntil.store(frame + 3);
            else if (world) worldPress.store(frame+2);
            else TRACE("[pmcs] field menu blocked at frame %llu",(unsigned long long)frame);
        }
        for (uint32_t off : {0u,4u,8u}) st32(status+off,ld32(status+off)&~button);
    }

    static thread_local uint64_t last=0, repeat=0;
    static thread_local float x=0, y=0;
    static thread_local bool dragging=false;
    const auto session=menuSession.load();
    const auto menu=session ? ld32(0x100b5f6c) : 0;
    shoulder.store(0);
    if (pmcs::shop_input(status)) {
        pointer.store(0);
        dragging=false;
        return;
    }
    if (worldMenu.load() && (!menu || !ld32(menu) || !ld8(menu+0x24))) {
        worldMenu.store(false);
        menuSession.store(0);
    }
    if(menu && frame && (field==FieldMenu::Open || worldMenu.load()) && ld32(menu)==2) {
        menuSession.store(frame+1);
        if(!pointer.load()) {
            x=658; y=46; last=frame; repeat=0;
            dragging=false;
            LOG("[Plus] Menue geoeffnet");
        }
        const float dt=float(std::min<uint64_t>(frame-last,3));
        last=frame;
        const bool help=pmcs::help_visible();
        if(ld16(status+0x56)) {
            x=std::clamp((ld16(status+0x52)-92.f)*1280/3883,0.f,1279.f);
            y=std::clamp((3841.f-ld16(status+0x54))*720/3694,0.f,719.f);
            if(help && !help_tab_hit(x,y)) {
                for(uint32_t off:{0x52u,0x5au,0x62u}) st16(status+off+4,0);
            }
            pointer.store(pack(x,y));
            dragging=false;
            return;
        }
        const auto held=ld32(status);
        const int dx=!!(held&input::kRight)-!!(held&input::kLeft);
        const int dy=!!(held&input::kDown)-!!(held&input::kUp);
        if(!dx && !dy) repeat=0;
        else if(!repeat) {
            navigate(x,y,dx,dy);
            repeat=frame+20;
        } else if(frame>=repeat) {
            x=std::clamp(x+dt*6*dx,0.f,1279.f);
            y=std::clamp(y+dt*6*dy,0.f,719.f);
        }
        const float lx=ldf32(status+12),ly=ldf32(status+16);
        const float mag=std::hypot(lx,ly);
        if(mag>.18f) {
            const float speed=dt*16.f*(std::min(mag,1.f)-.18f)/(.82f*mag);
            x=std::clamp(x+speed*lx,0.f,1279.f);
            y=std::clamp(y-speed*ly,0.f,719.f);
        }
        bool down=(held&input::kA)!=0 && (!help || help_tab_hit(x,y));
        if(!down && !dragging && !(held&input::kB))
            shoulder.store(int(!!(held&input::kZR))-int(!!(held&input::kZL)));
        if(dragging!=down) TRACE("[pmcs] touch %d at %.1f %.1f",int(down),x,y);
        for(uint32_t off:{0u,4u,8u})
            st32(status+off,ld32(status+off)&~(input::kA|input::kUp|input::kDown|input::kLeft|input::kRight));
        stf32(status+12,0); stf32(status+16,0);
        pointer.store(pack(x,y)|(down ? 0x40000000u : 0));
        dragging=down;
        if(down) touch(status,x,y);
        return;
    }
    if(session && frame>session) menuSession.store(0);
    helpUntil.store(0);
    if(pointer.exchange(0)) { LOG("[Plus] Menue geschlossen"); last=0; }
    const float ax=ldf32(status+0x14), ay=ldf32(status+0x18);
    const float magnitude=std::hypot(ax,ay);
    const auto point=scissors.load();
    if(!frame || frame>traceUntil.load() || !point || ld16(status+0x56) || !(magnitude>.18f)) {
        last=0;
        return;
    }
    const float sx=float(point&4095), sy=float((point>>12)&4095);
    if(!last || frame-last>3) {
        x=sx; y=sy;
        TRACE("[pmcs] scissors contact %.1f %.1f",x,y);
    } else {
        // Limit lead over the game's accepted point so an overshoot at
        // a corner cannot leave the touch far away from the scissors.
        const float speed=float(frame-last)*9.f*(std::min(magnitude,1.f)-.18f)/(.82f*magnitude);
        x=std::clamp(sx+std::clamp(x-sx,-24.f,24.f)+speed*ax,0.f,1279.f);
        y=std::clamp(sy+std::clamp(y-sy,-24.f,24.f)-speed*ay,0.f,719.f);
    }
    last=frame;
    touch(status,x,y);
}
