#include "runtime.h"
#include "input.h"
#include "gfx/renderer.h"
#include "overlay/hostui.h"
#include "pmcs_controls.h"
#include "pmcs_touch.h"
#ifdef __ANDROID__
#include "gfx/display_modes.h"
#endif
#ifdef __SWITCH__
#include "../../switch/platform.hpp"
#endif
#include <atomic>
#include <algorithm>
#include <cmath>

namespace pmcs {
static std::atomic<int> mode{-1};
bool handheld() {
#ifdef __SWITCH__
    if (!sd::handheld_mode()) return false;
#endif
    int value=mode.load();
    if (value>=0) return value!=0;
    std::string setting;
    bool initial=hostui::get("pmcsHandheldTouch",setting) ? setting=="1" : default_handheld;
    mode.compare_exchange_strong(value,int(initial));
    return mode.load()!=0;
}
void set_handheld(bool enabled) {
    panel.reset();
    mode.store(int(enabled));
    hostui::set("pmcsHandheldTouch",enabled ? "1" : "0");
}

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
static std::atomic<uint64_t> traceUntil{};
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

// A single VPAD edge belongs to the next eligible guest input poll.
// The owner at 100B5F6C is shared by the field and the world map.
static std::atomic<uint64_t> menuPress{};
static uint32_t menu_owner() {
    const auto addr=ld32(0x100b5f6c);
    return addr>=mem::kMem2Start && addr<=mem::kMem2End-0x28 ? addr : 0;
}
static bool guest_object(uint32_t addr,uint32_t bytes) {
    return addr>=mem::kMem2Start && addr<=mem::kMem2End-bytes && !(addr&3);
}
// CNFP01 TalkMgr. 025E65E4 walks additional talk handles at +0x10.
// 025E49EC resolves the primary window through +0x18. Its BusyTalk
// predicate at 025EC26C accepts only states 0 and 14 as inactive.
static bool dialogue_idle() {
    const auto mgr=ld32(0x100b5f7c);
    if (!guest_object(mgr,0x1c) || ld32(mgr+0x10)!=mgr+0x10) return false;
    const auto handle=ld32(mgr+0x18);
    if (!guest_object(handle,8)) return false;
    const auto window=ld32(handle+4);
    if (!guest_object(window,0x1931)) return false;
    const auto state=ld32(window+0x1910);
    return (state==0 || state==14) && !ld8(window+0x1930);
}
static bool take_menu_press(bool world=false) {
    const auto edge=menuPress.exchange(0);
    if (!edge || edge!=render::frame_count()+1) return false;
    const auto owner=menu_owner();
    if (!owner) return false;
    const auto state=ld32(owner);
    if (state && !(world && state==4 && ld8(owner+0x24))) return false;
    return dialogue_idle() && !pmcs::help_visible() && traceUntil.load()<render::frame_count();
}
extern "C" void pmcs_world_request(Cpu* c, unsigned) {
    // At 0265D938 the game itself has already checked world-map focus.
    // Check native requests as well as the remapped host trigger.
    const bool requested=take_menu_press(true);
    if (!dialogue_idle()) c->r[3]=0;
    else if (requested) c->r[3]=1;
}
extern "C" void pmcs_world_open(Cpu*, unsigned) {
    menuPress.store(0);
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
void pmcs::reset_controls() {
    menuPress=0; pointer=0; shoulder=0; traceUntil=0; helpUntil=0; scissors=0;
    reset_shop_input();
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
    if (field<mem::kMem2Start || field>mem::kMem2End-0x69) return FieldMenu::Blocked;
    // The field can be paused while its menu owns input.
    if (ld32(field+0x38)==29 || ld32(field+0x38)==30) return FieldMenu::Open;
    if (ld8(field+0x68) || !ld8(field+0x54) || ld8(field+0x55) ||
        ld8(field+0x58) || ld8(field+0x5b)) return FieldMenu::Blocked;
    switch (ld32(field+0x38)) {
        case 11: return FieldMenu::Ready; // interactive field update (022B3638)
        default: return FieldMenu::Blocked;
    }
}

extern "C" int pmcs_menu_request() {
    if (!take_menu_press() || field_menu()!=FieldMenu::Ready) return 0;
    // Follow 022B26E4 -> 02323920 to the current field actor.
    // 023226DC tests a pending native action (0x80) and vetoes from
    // 0231D110, 0231B1B0 and 0231B370. A host press is independent:
    // check the control locks without requiring a native action.
    auto mgr=ld32(0x100b5ef0);
    if (!guest_object(mgr,16)) return 0;
    auto list=ld32(mgr+12);
    if (!guest_object(list,4)) return 0;
    auto entry=ld32(list);
    if (!guest_object(entry,8)) return 0;
    auto actor=ld32(entry+4);
    if (!guest_object(actor,0xcd6)) return 0;
    // 0231BB80 checks the active actor. Scripted actors may still
    // receive field updates during the harbour arrival.
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    // 0231BB70 and 0231D0B0 mask the action flags. 0231D110 tests
    // only bit 2 at actor + 0xC08 + 0x50. Neither word must be zero.
    const bool locked=(ld32(actor+0x97c)&0x626u) || (ld32(actor+0xc58)&4u);
#else
    const bool locked=ld32(actor+0x97c) || ld32(actor+0xc58);
#endif
    if (!(ld32(actor+0x520)&1) || locked ||
        ld16(actor+0xcd4) || ld16(actor+0xcc4)) {
        LOG("[Plus] field input locked");
        return 0;
    }
    LOG("[Plus] field menu requested");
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
    // Read the same owner/state as 024171EC and 024175AC before any
    // touch early return. A tap can finish the Out animation without B.
    const auto menu=menu_owner();
    const auto state=menu ? ld32(menu) : 0;
    const bool interactive=state==2 && (field==FieldMenu::Open || ld8(menu+0x24));
    static thread_local uint64_t last=0, repeat=0;
    static thread_local float x=0, y=0;
    static thread_local bool dragging=false;
    shoulder.store(0);
    if (!interactive) {
        helpUntil.store(0);
        if (pointer.exchange(0)) LOG("[Plus] Menue geschlossen");
        dragging=false;
        last=repeat=0;
    }
    pmcs::TouchSample contact{};
    const bool finger=pmcs::handheld() && pmcs::panel.read(contact);
    const bool selling=pmcs::sell_input(status,finger || ld16(status+0x56));
#ifdef __ANDROID__
    // One physical screen: show the touch sheet only while its menu owns
    // input. The TV scan keeps running underneath the full-screen menu.
    float shopX,shopY,shopWidth,shopHeight;
    gfx::g_startup_gamepad = interactive || selling || pmcs::shop_focus(shopX,shopY,shopWidth,shopHeight);
#endif
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    // A second VPADRead in this frame has no trigger bit. Keep the
    // first sample until the field/map hook consumes it exactly once.
    const auto pending=menuPress.load();
    if (pending && (pending!=frame+1 || interactive || !menu || finger || selling || !dialogue_idle()))
        menuPress.store(0);
#else
    menuPress.store(0);
#endif
    if (button) {
        if (!finger && !selling && menu && (ld32(status+4) & button)) {
            if (interactive) {
                // Use the menu's native Back action. Touch and controller
                // exits then follow exactly the same guest state machine.
                st32(status,ld32(status)|input::kB);
                st32(status+4,ld32(status+4)|input::kB);
            } else if ((state==0 || (state==4 && ld8(menu+0x24))) && dialogue_idle() && !pmcs::help_visible() && traceUntil.load()<frame) {
                menuPress.store(frame+1);
            }
        }
        for (uint32_t off : {0u,4u,8u}) st32(status+off,ld32(status+off)&~button);
    }

    if (finger) {
        for (uint32_t off : {0x52u,0x5au,0x62u}) {
            st16(status+off,contact.x);
            st16(status+off+2,contact.y);
            st16(status+off+4,contact.down ? 1 : 0);
            st16(status+off+6,contact.down ? 0 : 3);
        }
        pointer.store(0);
        dragging=false;
        last=repeat=0;
        return;
    }
    if (selling || pmcs::shop_input(status)) {
        pointer.store(0);
        dragging=false;
        return;
    }
    if (interactive && frame) {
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
