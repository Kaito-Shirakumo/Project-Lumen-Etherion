#include "../src/pmcs_touch.h"
#include <cassert>

int main() {
#ifdef _WIN32
    static_assert(!pmcs::default_handheld);
#elif defined(__linux__) || defined(__ANDROID__)
    static_assert(pmcs::default_handheld);
#endif
    pmcs::TouchPanel panel;
    pmcs::TouchSample s{};
    auto check=[&](int w,int h,int x,int y) {
        assert(int((s.x-92)/3883.0*w)==x);
        assert(int((3841-s.y)/3694.0*h)==y);
    };
    assert(!panel.read(s));
    panel.press(1,0,10,0,0);
    panel.press(1,1,10,1,1);
    panel.move(2,0,10,1,1);
    panel.move(1,0,11,1,1);
    panel.lift(1,1,false);
    assert(panel.read(s) && s.down);
    check(1280,720,0,0);
    panel.move(1,0,10,.5f,.5f);
    assert(panel.read(s) && s.down);
    check(1280,720,640,360);
    check(854,480,427,240);
    panel.move(1,0,10,1.2f,1);
    assert(panel.read(s) && s.down);
    check(1280,720,1279,719);
    check(854,480,853,479);
    panel.lift(1,0,false);
    assert(panel.read(s) && !s.down);
    assert(!panel.read(s));
    panel.press(2,3,10,.25f,.25f);
    panel.lift(2,3,false);
    assert(panel.read(s) && s.down);
    assert(panel.read(s) && !s.down);
    panel.press(2,3,10,0,0);
    panel.lift(2,3,true);
    assert(panel.read(s) && !s.down);
    panel.press(2,3,10,0,0);
    panel.reset();
    assert(!panel.read(s));
}
