#include "runtime.h"
#include "input.h"
#include "gfx/renderer.h"
#include "overlay/hostui.h"
#include "pmcs_controls.h"
#include <atomic>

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

extern "C" void __real_imp_vpad_VPADRead(Cpu*);
extern "C" void __wrap_imp_vpad_VPADRead(Cpu* c) {
    const uint32_t status=arg(c,1);
    __real_imp_vpad_VPADRead(c);
    if (!status || c->r[3]!=1) return;
    constexpr uint32_t buttons[]={input::kPlus,input::kStickL,input::kStickR,input::kMinus,0};
    const auto button=buttons[pmcs::menu_key()];
    if (!button) return;
    // A held button produces one sequence. Keep a release interval long
    // enough for a 30 Hz input poll between taps on the 60 Hz scan clock.
    static uint64_t start=0;
    static bool active=false, second=false;
    const uint64_t frame=render::frame_count();
    const bool pressed=(ld32(status+4)&button)!=0;
    for (uint32_t off : {0u,4u,8u}) st32(status+off,ld32(status+off)&~button);
    if (ld16(status+0x56)) { active=false; return; }
    if (pressed && !active) {
        start=frame;
        active=true;
        second=false;
        TRACE("[pmcs] menu tap 1 at frame %llu",(unsigned long long)frame);
    }
    if (!active) return;
    const uint64_t elapsed=frame-start;
    if (elapsed>=15) { active=false; return; }
    if (elapsed>=4 && elapsed<10) return;
    if (elapsed>=10 && !second) {
        second=true;
        TRACE("[pmcs] menu tap 2 at frame %llu",(unsigned long long)frame);
    }
    for (uint32_t off : {0x52u,0x5au,0x62u}) {
        st16(status+off,2033);    // x = 0.50
        st16(status+off+2,second ? 1846 : 590); // reveal at 88%, then lower half of Open Menu at 54%
        st16(status+off+4,1);
        st16(status+off+6,0);
    }
}
