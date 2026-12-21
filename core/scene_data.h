#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace autobot::core {

struct BuildInfo {
    std::string_view version;
    std::string_view platform;
    uint32_t logical_cpu_cores;
    uint32_t recommended_instances;
};

BuildInfo GetBuildInfo() noexcept;

}  // namespace autobot::core
