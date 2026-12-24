#pragma once

#include <cstdint>
#include <filesystem>

namespace boron::core {

// What the user's computer has. 0 = the system does not say.
struct DeviceInfo {
    uint32_t cores = 0;          // real ones
    uint32_t threads = 1;        // that can run at the same time; at least 1
    uint64_t memory = 0;         // bytes
    uint64_t memory_free = 0;    // that programs can still get
    uint64_t disk_free = 0;      // where the trainings are kept
    bool on_battery = false;
};
DeviceInfo ReadDevice(const std::filesystem::path& trainings);

}  // namespace boron::core
