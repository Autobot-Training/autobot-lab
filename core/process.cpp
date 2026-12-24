#include "core/process.h"

#include <chrono>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#else
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace boron::core {

namespace {

using Clock = std::chrono::steady_clock;

void Keep(std::string& output, const char* bytes, size_t n) {
    constexpr size_t kMost = 1 << 20;
    output.append(bytes, n);
    if (output.size() > 2 * kMost) output.erase(0, output.size() - kMost);
}

// Whether to stop waiting, and why.
bool Enough(RunResult& run, Clock::time_point until, const std::atomic<bool>* cancel) {
    run.cancelled = cancel && *cancel;
    run.timed_out = !run.cancelled && Clock::now() >= until;
    return run.cancelled || run.timed_out;
}

Clock::time_point After(double seconds) { return Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds)); }

}  // namespace

std::string AnswerOf(const RunResult& run) {
    constexpr std::string_view kMark = "BORON:";
    const std::string text = "\n" + run.output;
    const size_t at = text.rfind("\n" + std::string(kMark));
    if (at == std::string::npos) return {};
    const size_t begin = at + 1 + kMark.size();
    return text.substr(begin, text.find_first_of("\r\n", begin) - begin);
}

std::string LastLine(const std::string& output) {
    const size_t last = output.find_last_not_of(" \t\r\n");
    if (last == std::string::npos) return {};
    const size_t begin = output.find_last_of("\r\n", last);
    return output.substr(begin == std::string::npos ? 0 : begin + 1, last - (begin == std::string::npos ? static_cast<size_t>(-1) : begin));
}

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

RunResult Run(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, double seconds, const std::atomic<bool>* cancel) {
    RunResult out;
    const auto until = After(seconds);
    std::wstring line = Quoted(program.wstring());
    for (const auto& arg : args) line += L" " + Quoted(arg.wstring());
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE from = nullptr, to = nullptr;
    if (!CreatePipe(&from, &to, &inherit, 0)) return out;
    SetHandleInformation(from, HANDLE_FLAG_INHERIT, 0);
    const HANDLE nothing = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    // A virtual environment's python.exe starts the real one, so both are put into a job and end together.
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = nothing;
    startup.hStdOutput = startup.hStdError = to;
    PROCESS_INFORMATION info{};
    const bool started = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info);
    if (!started) out.output = "Could not start " + program.string() + " (error " + std::to_string(GetLastError()) + ")";
    CloseHandle(to);
    CloseHandle(nothing);
    if (started) {
        AssignProcessToJobObject(job, info.hProcess);
        ResumeThread(info.hThread);
        const auto drain = [&] {
            char bytes[4096];
            DWORD waiting = 0, n = 0;
            while (PeekNamedPipe(from, nullptr, 0, nullptr, &waiting, nullptr) && waiting > 0 &&
                   ReadFile(from, bytes, std::min<DWORD>(waiting, sizeof(bytes)), &n, nullptr) && n > 0) Keep(out.output, bytes, n);
        };
        while (WaitForSingleObject(info.hProcess, 20) == WAIT_TIMEOUT) {
            drain();
            if (Enough(out, until, cancel)) break;
        }
        if (!out.cancelled && !out.timed_out) {
            drain();
            DWORD code = 0;
            GetExitCodeProcess(info.hProcess, &code);
            out.exit_code = static_cast<int>(code);
        }
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
    }
    CloseHandle(from);
    CloseHandle(job);
    return out;
}

struct Worker::Handles {
    HANDLE to = nullptr, from = nullptr, process = nullptr, job = nullptr;
};

std::unique_ptr<Worker> Worker::Start(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, const std::filesystem::path& log,
                                      std::string& out_error) {
    std::wstring line = Quoted(program.wstring());
    for (const auto& arg : args) line += L" " + Quoted(arg.wstring());
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    auto h = std::make_unique<Handles>();
    HANDLE its_input = nullptr, its_output = nullptr;
    if (!CreatePipe(&its_input, &h->to, &inherit, 1 << 20) || !CreatePipe(&h->from, &its_output, &inherit, 1 << 20)) {
        out_error = "Could not create a pipe (error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    SetHandleInformation(h->to, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(h->from, HANDLE_FLAG_INHERIT, 0);
    const HANDLE errors = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    // The system closes the job when this program ends, and with it everything inside.
    h->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(h->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = its_input;
    startup.hStdOutput = its_output;
    startup.hStdError = errors;
    PROCESS_INFORMATION info{};
    const bool started = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info);
    if (!started) out_error = "Could not start " + program.string() + " (error " + std::to_string(GetLastError()) + ")";
    CloseHandle(its_input);
    CloseHandle(its_output);
    CloseHandle(errors);
    if (started) {
        AssignProcessToJobObject(h->job, info.hProcess);
        ResumeThread(info.hThread);
        CloseHandle(info.hThread);
        h->process = info.hProcess;
    }
    std::unique_ptr<Worker> worker(new Worker(std::move(h)));
    return started ? std::move(worker) : nullptr;
}

Worker::~Worker() {
    CloseHandle(handles_->to);
    if (handles_->process) {
        WaitForSingleObject(handles_->process, 1000);
        CloseHandle(handles_->process);
    }
    CloseHandle(handles_->from);
    CloseHandle(handles_->job);
}

bool Worker::Write(const void* bytes, size_t n) {
    const char* at = static_cast<const char*>(bytes);
    while (n > 0) {
        DWORD done = 0;
        if (!WriteFile(handles_->to, at, static_cast<DWORD>(std::min<size_t>(n, 1 << 20)), &done, nullptr)) return false;
        at += done;
        n -= done;
    }
    return true;
}

Worker::Got Worker::Read(void* bytes, size_t n, double seconds) {
    const auto until = After(seconds);
    for (int tries = 0; arrived_.size() < n; ++tries) {
        DWORD waiting = 0, done = 0;
        if (!PeekNamedPipe(handles_->from, nullptr, 0, nullptr, &waiting, nullptr)) return Got::Ended;
        if (waiting == 0) {
            if (Clock::now() >= until) return Got::NotYet;
            // An answer usually takes well under a millisecond, and Sleep(1) up to 15.
            if (tries < 2000) SwitchToThread();
            else Sleep(1);
            continue;
        }
        const size_t at = arrived_.size();
        arrived_.resize(at + waiting);
        if (!ReadFile(handles_->from, arrived_.data() + at, waiting, &done, nullptr)) done = 0;
        arrived_.resize(at + done);
    }
    std::copy_n(arrived_.data(), n, static_cast<char*>(bytes));
    arrived_.erase(0, n);
    return Got::All;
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

RunResult Run(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, double seconds, const std::atomic<bool>* cancel) {
    RunResult out;
    const auto until = After(seconds);
    // As above: all set up before fork().
    std::vector<std::string> text{program.string()};
    for (const auto& arg : args) text.push_back(arg.string());
    std::vector<char*> argv;
    for (auto& t : text) argv.push_back(t.data());
    argv.push_back(nullptr);
    const std::string failed = "Could not start " + text[0] + "\n";
    const long limit = sysconf(_SC_OPEN_MAX);
    const int files = static_cast<int>(limit < 0 ? 4096 : std::min(limit, 4096L));
    int ends[2];
    if (pipe(ends) != 0) return out;
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    const pid_t child = fork();
    if (child == 0) {
        setpgid(0, 0);  // a group of its own, so that it can be ended together with what it starts
        dup2(open("/dev/null", O_RDONLY), 0);
        dup2(ends[1], 1);
        dup2(ends[1], 2);
        for (int fd = 3; fd < files; ++fd) close(fd);
        execv(argv[0], argv.data());
        [[maybe_unused]] const auto n = write(1, failed.data(), failed.size());
        _exit(127);
    }
    close(ends[1]);
    if (child < 0) {
        close(ends[0]);
        return out;
    }
    setpgid(child, child);  // whoever of the two comes first
    fcntl(ends[0], F_SETFL, O_NONBLOCK);
    const auto drain = [&] {
        char bytes[4096];
        ssize_t n;
        while ((n = read(ends[0], bytes, sizeof(bytes))) > 0) Keep(out.output, bytes, static_cast<size_t>(n));
        return n != 0;  // false once nobody can write any more
    };
    int status = 0;
    bool ended = false, open = true;
    while (!ended && !Enough(out, until, cancel)) {
        pollfd wait{open ? ends[0] : -1, POLLIN, 0};
        poll(&wait, 1, open ? 20 : 2);
        if (open) open = drain();
        const pid_t done = waitpid(child, &status, WNOHANG);
        ended = done == child || (done < 0 && errno != EINTR);
    }
    if (!ended) {
        kill(-child, SIGKILL);
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    } else {
        drain();
        out.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    close(ends[0]);
    return out;
}

struct Worker::Handles {
    int to = -1, from = -1;
    pid_t process = -1;
};

std::unique_ptr<Worker> Worker::Start(const std::filesystem::path& program, const std::vector<std::filesystem::path>& args, const std::filesystem::path& log,
                                      std::string& out_error) {
    // All set up before fork(), as above.
    std::vector<std::string> text{program.string()};
    for (const auto& arg : args) text.push_back(arg.string());
    std::vector<char*> argv;
    for (auto& t : text) argv.push_back(t.data());
    argv.push_back(nullptr);
    const std::string failed = "Could not start " + text[0] + "\n";
    const long limit = sysconf(_SC_OPEN_MAX);
    const int files = static_cast<int>(limit < 0 ? 4096 : std::min(limit, 4096L));
    signal(SIGPIPE, SIG_IGN);  // writing to a program that has ended is an error, not the end of this one
    int in[2], back[2];
    if (pipe(in) != 0) {
        out_error = std::string("Could not create a pipe: ") + std::strerror(errno);
        return nullptr;
    }
    if (pipe(back) != 0) {
        out_error = std::string("Could not create a pipe: ") + std::strerror(errno);
        close(in[0]);
        close(in[1]);
        return nullptr;
    }
    for (const int fd : {in[0], in[1], back[0], back[1]}) fcntl(fd, F_SETFD, FD_CLOEXEC);
    const int errors = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    const pid_t child = fork();
    if (child == 0) {
        setpgid(0, 0);
        dup2(in[0], 0);
        dup2(back[1], 1);
        dup2(errors >= 0 ? errors : open("/dev/null", O_WRONLY), 2);
        for (int fd = 3; fd < files; ++fd) close(fd);
        execv(argv[0], argv.data());
        [[maybe_unused]] const auto n = write(2, failed.data(), failed.size());
        _exit(127);
    }
    close(in[0]);
    close(back[1]);
    if (errors >= 0) close(errors);
    if (child < 0) {
        out_error = std::string("Could not start the program: ") + std::strerror(errno);
        close(in[1]);
        close(back[0]);
        return nullptr;
    }
    setpgid(child, child);
    fcntl(back[0], F_SETFL, O_NONBLOCK);
    auto h = std::make_unique<Handles>();
    h->to = in[1];
    h->from = back[0];
    h->process = child;
    return std::unique_ptr<Worker>(new Worker(std::move(h)));
}

Worker::~Worker() {
    close(handles_->to);  // tells it to end by itself
    const auto until = After(1);
    pid_t done;
    while ((done = waitpid(handles_->process, nullptr, WNOHANG)) == 0 && Clock::now() < until) usleep(5000);
    kill(-handles_->process, SIGKILL);
    if (done == 0) while (waitpid(handles_->process, nullptr, 0) < 0 && errno == EINTR) {}
    close(handles_->from);
}

bool Worker::Write(const void* bytes, size_t n) {
    const char* at = static_cast<const char*>(bytes);
    while (n > 0) {
        const ssize_t done = write(handles_->to, at, n);
        if (done < 0 && errno == EINTR) continue;
        if (done <= 0) return false;
        at += done;
        n -= static_cast<size_t>(done);
    }
    return true;
}

Worker::Got Worker::Read(void* bytes, size_t n, double seconds) {
    const auto until = After(seconds);
    while (arrived_.size() < n) {
        char buffer[65536];
        const ssize_t done = read(handles_->from, buffer, sizeof(buffer));
        if (done > 0) {
            arrived_.append(buffer, static_cast<size_t>(done));
            continue;
        }
        if (done == 0) return Got::Ended;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return Got::Ended;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
        if (left <= 0) return Got::NotYet;
        pollfd wait{handles_->from, POLLIN, 0};
        poll(&wait, 1, static_cast<int>(left));
    }
    std::copy_n(arrived_.data(), n, static_cast<char*>(bytes));
    arrived_.erase(0, n);
    return Got::All;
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

Worker::Worker(std::unique_ptr<Handles> handles) : handles_(std::move(handles)) {}

}  // namespace boron::core
