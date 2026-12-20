#pragma once
#include <atomic>
#include <cstdint>
namespace pmcs {
inline std::atomic<bool> boot_tv{false};
inline bool boot_black(uint64_t frame) {
    // Limit the wait for builds that omit scene markers.
    return frame <= 1 || (frame < 180 && !boot_tv.load(std::memory_order_relaxed));
}
}
