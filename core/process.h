#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// What macOS, Windows and Linux each do in their own way. Everything else in core/ is the same everywhere.
namespace boron::core {

// Starts a program that lives on by itself: closing or crashing the caller does not touch it. It has no
// window and no input or output.
bool StartDetached(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, std::string& out_error);

// Holds a file for as long as it exists. The system lets go of it when the program ends, however it ends,
// so a held lock proves that its owner is alive.
class FileLock {
public:
    // Null when another program or another lock holds it, or when the file cannot be created.
    static std::unique_ptr<FileLock> Take(const std::filesystem::path& file);
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

private:
    explicit FileLock(void* handle) : handle_(handle) {}
    void* handle_;
};
bool IsLocked(const std::filesystem::path& file);

// Lets every other program go first. This program still gets all the time the others leave.
void LowerPriority();

}  // namespace boron::core
