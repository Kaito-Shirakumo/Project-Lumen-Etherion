#pragma once
#include <atomic>
namespace pmcs {
inline std::atomic<bool> restart_requested{false};
bool restart_desktop();
}
