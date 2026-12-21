#include "core/scene_data.h"

#include <algorithm>
#include <thread>

namespace autobot::core {

BuildInfo GetBuildInfo() noexcept {
    const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
    const uint32_t recommended = (cores > 2u) ? (cores - 2u) : 1u;

#if defined(AUTOBOT_PLATFORM_MACOS)
    constexpr std::string_view kPlatform = "macOS";
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
    constexpr std::string_view kPlatform = "Windows";
#elif defined(AUTOBOT_PLATFORM_LINUX)
    constexpr std::string_view kPlatform = "Linux";
#else
    constexpr std::string_view kPlatform = "Unknown";
#endif

    return BuildInfo{
        .version = "0.1.0",
        .platform = kPlatform,
        .logical_cpu_cores = cores,
        .recommended_instances = recommended,
    };
}

}  // namespace autobot::core
