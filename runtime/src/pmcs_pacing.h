#pragma once
#include "interp.h"
#include <algorithm>
#include <atomic>

namespace pmcs {
// Recorded on the renderer thread and consumed by the F1 overlay there.
inline std::atomic<uint64_t> pictures{0};
inline std::atomic<uint64_t> repeated{0};
inline double lastPicture=0;
inline float intervals[120]{};
inline int intervalIndex=0;
inline void record_picture(double seconds) {
    if (lastPicture>0) {
        intervals[intervalIndex]=float((seconds-lastPicture)*1000);
        intervalIndex=(intervalIndex+1)%120;
    }
    lastPicture=seconds;
    ++pictures;
}
inline std::atomic<int> outputChoice{0}; // zero follows the monitor
inline int output_hz() {
    const int display=interp::display_hz();
    const int choice=outputChoice.load();
    return std::clamp(choice ? choice : (display>0 ? display : 60),30,
                      display>=30 ? display : 240);
}
inline int valid_output(int f) {
    switch (f) {
        case 30: case 40: case 60: case 90: case 120: case 240: return f;
        default: return 0;
    }
}
}
