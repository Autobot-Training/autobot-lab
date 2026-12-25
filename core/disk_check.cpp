#include "core/disk_check.h"

#include "core/text.h"
#include "core/training_check.h"

#include <atomic>

namespace boron::core {

namespace {
constexpr uint64_t kReal = ~uint64_t{0};
std::atomic<uint64_t> pretended{kReal};

std::optional<uint64_t> Free(const std::filesystem::path& path) {
    if (const uint64_t bytes = pretended; bytes != kReal) return bytes;
    // The folder may not exist yet.
    std::error_code ec;
    std::filesystem::path at = std::filesystem::absolute(path, ec);
    while (!std::filesystem::exists(at, ec) && at.has_relative_path()) at = at.parent_path();
    const auto space = std::filesystem::space(at, ec);
    return ec ? std::nullopt : std::optional<uint64_t>(space.available);
}

}  // namespace

uint64_t FreeDisk(const std::filesystem::path& path) { return Free(path).value_or(0); }

bool HasRoom(const std::filesystem::path& path, uint64_t bytes, std::string& out_error) {
    const auto free = Free(path);
    if (!free || bytes <= *free) return true;
    out_error = Say("disk.too_little", {{"needed", DiskText(bytes)}, {"free", DiskText(*free)}});
    return false;
}

std::string WithDiskNote(std::string done, const std::filesystem::path& path) {
    const auto free = Free(path);
    if (!free || *free >= kGoodDisk) return done;
    return Say("disk.little", {{"done", done}, {"free", DiskText(*free)}});
}

void PretendFreeDisk(std::optional<uint64_t> bytes) { pretended = bytes.value_or(kReal); }

}  // namespace boron::core
