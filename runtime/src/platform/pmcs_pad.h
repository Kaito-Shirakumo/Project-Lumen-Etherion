#pragma once
#include <mutex>
#include <cstdint>

namespace pmcs {
struct AndroidPad {
    std::mutex mutex;
    uint32_t buttons{}, taps{};
    float lx{}, ly{}, rx{}, ry{};
};
inline AndroidPad androidPad;
template<class State> void apply_pad(State& p) {
    auto& pad=androidPad;
    std::lock_guard lock(pad.mutex);
    p.buttons |= pad.buttons | pad.taps;
    pad.taps=0;
    if (pad.lx || pad.ly) { p.lx=pad.lx; p.ly=pad.ly; }
    if (pad.rx || pad.ry) { p.rx=pad.rx; p.ry=pad.ry; }
}
}
