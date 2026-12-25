#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace boron::core {

inline constexpr uint64_t kLeastDisk = 200'000'000;    // below it no training starts
inline constexpr uint64_t kGoodDisk = 2'000'000'000;   // below it the user is told
inline constexpr uint64_t kSpareDisk = 50'000'000;     // that an import or export leaves, so that the project can still be saved

// Where `path` is, or will be. 0 = the system does not say.
uint64_t FreeDisk(const std::filesystem::path& path);
// Whether `bytes` more fit there. Ask before writing. True when the system does not say.
bool HasRoom(const std::filesystem::path& path, uint64_t bytes, std::string& out_error);
// `done`, and that little space is left there, if so.
std::string WithDiskNote(std::string done, const std::filesystem::path& path);

// For tests: what FreeDisk() answers from now on.
void PretendFreeDisk(std::optional<uint64_t> bytes);

}  // namespace boron::core
