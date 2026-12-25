#include "core/file_io.h"

#include "core/disk_check.h"
#include "core/text.h"
#include "core/training_check.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <thread>

namespace boron::core {

namespace {

std::filesystem::path NewName(std::filesystem::path file) { return file += ".tmp"; }

}  // namespace

bool WriteNew(const std::filesystem::path& file, std::string_view bytes, std::string& out_error) {
    std::ofstream out(NewName(file), std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (out.good()) return true;
    // Systems keep some space for themselves, so a write can fail although a few megabytes are said to be free.
    const uint64_t free = FreeDisk(file);
    out_error = free && free < kSpareDisk ? Say("disk.full", {{"free", DiskText(free)}}) : "Could not write " + file.string();
    out.close();
    std::error_code ec;
    std::filesystem::remove(NewName(file), ec);  // it would fill a full disk even more
    return false;
}

bool PutInPlace(const std::filesystem::path& file, std::string& out_error) {
    // Windows refuses while another program is reading the file, which takes a moment at most.
    std::error_code ec;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (attempt > 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        std::filesystem::rename(NewName(file), file, ec);
        if (!ec) return true;
    }
    out_error = "Could not replace " + file.string() + ": " + ec.message();
    return false;
}

bool ReplaceFile(const std::filesystem::path& file, std::string_view bytes, std::string& out_error) {
    return WriteNew(file, bytes, out_error) && PutInPlace(file, out_error);
}

bool ReadFile(const std::filesystem::path& file, std::string& out_bytes, std::string& out_error) {
    std::ifstream in(file, std::ios::binary);
    if (in.is_open()) out_bytes.assign(std::istreambuf_iterator<char>(in), {});
    if (!in.is_open() || in.bad()) {
        out_error = "Could not read " + file.string();
        return false;
    }
    return true;
}

std::string DateAndTime() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d_%H-%M-%S", &local);
    return text;
}

}  // namespace boron::core
