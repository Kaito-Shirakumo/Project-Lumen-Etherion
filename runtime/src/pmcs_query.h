#pragma once
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace pmcs {
// CNFP01 issues one indexed quad between QueryBegin and QueryEnd.
// Carry its address in an unused context word in the ordered GX2 stream.
inline constexpr uint32_t queryReg = 0xa009;
inline std::mutex queryLock;
inline std::unordered_map<uint32_t,uint64_t> samples;
}
