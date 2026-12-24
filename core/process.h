#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// What macOS, Windows and Linux each do in their own way. Everything else in core/ is the same everywhere.
namespace boron::core {

// Starts a program that lives on by itself: closing or crashing the caller does not touch it. It has no
// window and no input or output.
bool StartDetached(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, std::string& out_error);

struct RunResult {
    int exit_code = -1;        // -1 = it did not end by itself
    bool timed_out = false, cancelled = false;
    std::string output;        // what it printed, errors too; the last megabyte
};
// Runs a program without a window or input and waits for it. It ends with everything it started when the
// time is up or `cancel` becomes true.
RunResult Run(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, double seconds,
              const std::atomic<bool>* cancel = nullptr);
// A program that works for this one and ends with it, however this one ends. They talk over its input and output.
class Worker {
public:
    // What it prints as errors goes into `log`.
    static std::unique_ptr<Worker> Start(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args,
                                         const std::filesystem::path& log, std::string& out_error);
    ~Worker();  // stops it, with everything it started
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    bool Write(const void* bytes, size_t n);  // false when it no longer listens
    enum class Got { All, NotYet, Ended };
    // Waits up to `seconds` for all `n` bytes. What has arrived by then is kept for the next call.
    Got Read(void* bytes, size_t n, double seconds);

private:
    struct Handles;
    explicit Worker(std::unique_ptr<Handles> handles);
    std::unique_ptr<Handles> handles_;
    std::string arrived_;
};

// Our Python scripts print their result on a line that starts with "BORON:". Without that word, or empty.
std::string AnswerOf(const RunResult& run);
// The last line with something on it: what went wrong, for a Python error.
std::string LastLine(const std::string& output);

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
