#pragma once
#include <atomic>
#include <string_view>

namespace pmcs {
inline std::atomic<bool> bonusRoom{false};
inline std::atomic<bool> towerInterior{false};
inline std::atomic<unsigned> fieldGeneration{};
inline void field_loaded(std::string_view stage) {
    ++fieldGeneration;
    towerInterior = stage == "RB_WallBreak" || stage == "RB_LongStairs";
    bonusRoom = stage == "DR_RedRoom" || stage == "DR_YellowRoom" ||
                stage == "DR_BlueRoom" || stage == "data_bonusroom";
}
}
