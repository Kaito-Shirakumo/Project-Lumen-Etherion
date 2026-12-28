#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace pmcs {
#ifdef __SWITCH__
inline constexpr bool default_handheld = true;
#else
inline constexpr bool default_handheld = false;
#endif

// VPAD has one stylus. SDL pumps events on the host thread, while the
// guest can poll more slowly. Keep a short tap until at least one read.
struct TouchSample {
    uint16_t x, y;
    bool down;
};

class TouchPanel {
    std::mutex mutex;
    uint64_t device{}, finger{};
    uint32_t window{};
    bool held{}, unread{}, release{};
    uint16_t x{}, y{};

    void position(float nx, float ny) {
        // Inverse of VPADGetTPCalibratedPoint[Ex]. Keep the last pixel in
        // bounds for both 854x480 and 1280x720, including the bottom right.
        x = uint16_t(92 + std::min(3882.f, std::ceil(std::clamp(nx,0.f,1.f)*3883)));
        y = uint16_t(3841 - std::min(3693.f, std::ceil(std::clamp(ny,0.f,1.f)*3694)));
    }
public:
    void press(uint64_t dev, uint64_t id, uint32_t win, float nx, float ny) {
        std::lock_guard lock(mutex);
        if (held || !std::isfinite(nx) || !std::isfinite(ny)) return;
        device=dev; finger=id; window=win;
        held=unread=true;
        position(nx,ny);
    }
    void move(uint64_t dev, uint64_t id, uint32_t win, float nx, float ny) {
        std::lock_guard lock(mutex);
        if (held && device==dev && finger==id && window==win && std::isfinite(nx) && std::isfinite(ny))
            position(nx,ny);
    }
    void lift(uint64_t dev, uint64_t id, bool canceled) {
        std::lock_guard lock(mutex);
        if (!held || device!=dev || finger!=id) return;
        held=false;
        if (canceled) unread=false;
        release=true;
    }
    void reset() {
        std::lock_guard lock(mutex);
        held=unread=release=false;
    }
    bool read(TouchSample& sample) {
        std::lock_guard lock(mutex);
        if (!held && !unread && !release) return false;
        sample={x,y,held || unread};
        unread=false;
        if (!sample.down) release=false;
        return true;
    }
};
inline TouchPanel panel;
bool handheld();
void set_handheld(bool enabled);
}
