#include "core/device.h"

#include <algorithm>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <vector>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPowerSources.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#else
#include <fstream>
#include <set>
#endif

namespace boron::core {
namespace {

#if defined(_WIN32)

void ReadSystem(DeviceInfo& d) {
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    std::vector<char> buffer(size);
    if (size && GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data()), &size)) {
        for (DWORD at = 0; at < size; ++d.cores) at += reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + at)->Size;
    }
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        d.memory = memory.ullTotalPhys;
        d.memory_free = memory.ullAvailPhys;
    }
    SYSTEM_POWER_STATUS power{};
    if (GetSystemPowerStatus(&power)) d.on_battery = power.ACLineStatus == 0;
}

#elif defined(__APPLE__)

template <typename T>
T Sysctl(const char* name) {
    T value{};
    size_t size = sizeof(value);
    return sysctlbyname(name, &value, &size, nullptr, 0) == 0 ? value : T{};
}

void ReadSystem(DeviceInfo& d) {
    d.cores = static_cast<uint32_t>(std::max(0, Sysctl<int>("hw.physicalcpu")));
    d.memory = Sysctl<uint64_t>("hw.memsize");
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const mach_port_t host = mach_host_self();
    if (host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count) == KERN_SUCCESS) {
        // Inactive memory holds old file contents, which the system gives up when asked.
        d.memory_free = (uint64_t{vm.free_count} + vm.inactive_count + vm.purgeable_count) * Sysctl<uint64_t>("hw.pagesize");
    }
    mach_port_deallocate(mach_task_self(), host);
    if (const CFTypeRef info = IOPSCopyPowerSourcesInfo()) {
        const CFStringRef source = IOPSGetProvidingPowerSourceType(info);
        d.on_battery = source && CFStringCompare(source, CFSTR(kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo;
        CFRelease(info);
    }
}

#else

std::string FirstLine(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::string line;
    std::getline(in, line);
    return line;
}

void ReadSystem(DeviceInfo& d) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::set<std::string> cores;  // threads of one core name the same siblings
    for (uint32_t i = 0; i < d.threads; ++i) {
        const auto siblings = FirstLine("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/topology/thread_siblings_list");
        if (!siblings.empty()) cores.insert(siblings);
    }
    d.cores = static_cast<uint32_t>(cores.size());
    std::ifstream memory("/proc/meminfo");
    std::string name, unit;
    for (uint64_t kb = 0; memory >> name >> kb;) {
        if (name == "MemTotal:") d.memory = kb * 1024;
        if (name == "MemAvailable:") d.memory_free = kb * 1024;
        std::getline(memory, unit);
    }
    bool mains = false, discharging = false;
    for (const auto& entry : fs::directory_iterator("/sys/class/power_supply", ec)) {
        if (FirstLine(entry.path() / "type") == "Mains") mains = mains || FirstLine(entry.path() / "online") == "1";
        else if (FirstLine(entry.path() / "scope") != "Device") discharging = discharging || FirstLine(entry.path() / "status") == "Discharging";
    }
    d.on_battery = discharging && !mains;
}

#endif

}  // namespace

DeviceInfo ReadDevice(const std::filesystem::path& trainings) {
    DeviceInfo d;
    d.threads = std::max(1u, std::thread::hardware_concurrency());
    ReadSystem(d);
    // The folder may not exist before the first training.
    std::error_code ec;
    std::filesystem::path at = std::filesystem::absolute(trainings, ec);
    while (!std::filesystem::exists(at, ec) && at.has_relative_path()) at = at.parent_path();
    const auto space = std::filesystem::space(at, ec);
    if (!ec) d.disk_free = space.available;
    return d;
}

}  // namespace boron::core
