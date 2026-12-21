#pragma once
#include <atomic>
#include <cstdint>
struct SDL_Window;
namespace pmcs {
void draw_warmup(SDL_Window*, int percent);
inline std::atomic<uint32_t> warm_total{0}, warm_done{0};
inline std::atomic<bool> title_loaded{false}, menu_drawn{false}, scan_ready{false};
}
