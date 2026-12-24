#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace boron::core {

// Writes the whole file, or leaves the old one as it was. A reader in another program sees one or the other.
bool ReplaceFile(const std::filesystem::path& file, std::string_view bytes, std::string& out_error);
// The two halves of it, for files that belong together: write all the new ones, then put them in place.
bool WriteNew(const std::filesystem::path& file, std::string_view bytes, std::string& out_error);
bool PutInPlace(const std::filesystem::path& file, std::string& out_error);
// Now, for the name of a file: 2026-12-24_14-05-33.
std::string DateAndTime();
bool ReadFile(const std::filesystem::path& file, std::string& out_bytes, std::string& out_error);

}  // namespace boron::core
