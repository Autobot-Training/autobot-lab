#include "core/process.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace boron::core {

#if defined(_WIN32)

namespace {

// One argument, quoted the way Windows programs take their command line apart.
std::wstring Quoted(const std::wstring& arg) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'"') out.append(slashes + 1, L'\\');  // doubles them, and one for the quote itself
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, L'\\');
    return out + L'"';
}

}  // namespace

bool StartDetached(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, std::string& out_error) {
    std::wstring line = Quoted(program.wstring());
    for (const auto& arg : args) line += L" " + Quoted(arg.wstring());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    const DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP;
    // Out of the caller's job, which could end it together with the caller. Some jobs do not allow that.
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &startup, &info) &&
        !CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &startup, &info)) {
        out_error = "Could not start " + program.string() + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return true;
}

std::unique_ptr<FileLock> FileLock::Take(const std::filesystem::path& file) {
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return h == INVALID_HANDLE_VALUE ? nullptr : std::unique_ptr<FileLock>(new FileLock(h));
}

FileLock::~FileLock() { CloseHandle(handle_); }

bool IsLocked(const std::filesystem::path& file) {
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(h);
    return false;
}

void LowerPriority() { SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); }

#else

bool StartDetached(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, std::string& out_error) {
    // All set up before fork(): afterwards the child may only make plain system calls.
    std::vector<std::string> text{program.string()};
    for (const auto& arg : args) text.push_back(arg.string());
    std::vector<char*> argv;
    for (auto& t : text) argv.push_back(t.data());
    argv.push_back(nullptr);
    const long limit = sysconf(_SC_OPEN_MAX);
    const int files = static_cast<int>(limit < 0 ? 4096 : std::min(limit, 4096L));
    int report[2];  // tells why the program did not start; closes by itself when it did
    if (pipe(report) != 0) {
        out_error = std::string("Could not start the program: ") + std::strerror(errno);
        return false;
    }
    fcntl(report[0], F_SETFD, FD_CLOEXEC);
    fcntl(report[1], F_SETFD, FD_CLOEXEC);

    const pid_t child = fork();
    if (child == 0) {
        // A session of its own, away from the caller's terminal. The second fork leaves nobody waiting for it.
        setsid();
        const pid_t grandchild = fork();
        if (grandchild == 0) {
            const int null = open("/dev/null", O_RDWR);
            for (int fd = 0; fd <= 2; ++fd) dup2(null, fd);
            for (int fd = 3; fd < files; ++fd) if (fd != report[1]) close(fd);
            execv(argv[0], argv.data());
        }
        if (grandchild <= 0) {
            const int why = errno;
            [[maybe_unused]] const auto n = write(report[1], &why, sizeof(why));
        }
        _exit(0);
    }
    int why = child < 0 ? errno : 0;
    close(report[1]);
    if (child > 0) {
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        ssize_t n;
        while ((n = read(report[0], &why, sizeof(why))) < 0 && errno == EINTR) {}
        if (n != sizeof(why)) why = 0;
    }
    close(report[0]);
    if (why != 0) out_error = "Could not start " + program.string() + ": " + std::strerror(why);
    return why == 0;
}

std::unique_ptr<FileLock> FileLock::Take(const std::filesystem::path& file) {
    const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return nullptr;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return nullptr;
    }
    return std::unique_ptr<FileLock>(new FileLock(reinterpret_cast<void*>(static_cast<intptr_t>(fd))));
}

FileLock::~FileLock() { close(static_cast<int>(reinterpret_cast<intptr_t>(handle_))); }

bool IsLocked(const std::filesystem::path& file) {
    const int fd = open(file.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    const bool locked = flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    close(fd);
    return locked;
}

void LowerPriority() { setpriority(PRIO_PROCESS, 0, 10); }

#endif

}  // namespace boron::core
