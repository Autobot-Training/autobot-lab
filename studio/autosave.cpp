#include "studio/autosave.h"

#include "core/file_io.h"
#include "core/project_files.h"
#include "core/scene_json.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <utility>

namespace boron::studio {

namespace fs = std::filesystem;

namespace {

// The same on every run and system, unlike std::hash.
std::string NameOf(const std::string& project_dir) {
    uint64_t h = 14695981039346656037ull;
    for (const unsigned char c : project_dir) h = (h ^ c) * 1099511628211ull;
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(h));
    return text;
}

// 2026-12-24 14:05
std::string Now() {
    std::string t = core::DateAndTime();
    t[10] = ' ';
    t[13] = ':';
    return t.substr(0, 16);
}

struct Note {
    uint64_t number = 0;
    std::string time;
};

// A slot counts only with its note, which is written last and deleted first.
std::optional<Note> ReadNote(const fs::path& slot, const std::string& project_dir) {
    std::string text, ignored;
    std::error_code ec;
    if (!fs::exists(slot / "copy.json", ec) || !core::ReadFile(slot / "copy.json", text, ignored)) return std::nullopt;
    try {
        const auto j = nlohmann::json::parse(text);
        if (j.at("project_dir").get<std::string>() != project_dir) return std::nullopt;
        return Note{j.at("number").get<uint64_t>(), j.at("time").get<std::string>()};
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}

std::string Write(const core::ProjectData& p, const fs::path& slot, const Note& note) {
    std::string error;
    std::error_code ec;
    fs::create_directories(slot, ec);
    fs::remove(slot / "copy.json", ec);
    try {
        if (!core::WriteProjectFiles(p, slot, error)) return error;
        const nlohmann::json j = {{"number", note.number}, {"time", note.time}, {"project_dir", p.project_dir}};
        core::ReplaceFile(slot / "copy.json", j.dump(2) + "\n", error);
    } catch (const std::exception& ex) {
        error = ex.what();
    }
    return error;
}

bool Same(const core::ProjectData& a, const core::ProjectData& b) {
    return a.terrain_heights == b.terrain_heights && core::ProjectToJson(a) == core::ProjectToJson(b);
}

}  // namespace

Autosave::Autosave(const fs::path& folder, const core::ProjectData& opened)
    : folder_(folder / NameOf(opened.project_dir)), project_dir_(opened.project_dir) {
    std::error_code ec;
    fs::create_directories(folder_, ec);
    if (ec) {
        failed_ = true;
        error_ = ec.message();
        return;
    }
    lock_ = core::FileLock::Take(folder_ / "open.lock");
    if (!lock_) return;

    const std::optional<Note> notes[2] = {ReadNote(Slot(0), project_dir_), ReadNote(Slot(1), project_dir_)};
    const int newest = notes[1] && (!notes[0] || notes[1]->number > notes[0]->number) ? 1 : 0;
    for (const int i : {newest, 1 - newest}) {
        if (!notes[i]) continue;
        Copy copy;
        std::string ignored;
        if (!core::ReadProjectFiles(Slot(i) / "project.json", copy.project, ignored)) continue;
        copy.project.project_dir = project_dir_;
        number_ = notes[newest]->number;
        next_ = 1 - i;
        if (Same(copy.project, opened)) {  // it ended right after saving
            Clear();
            return;
        }
        copy.time = notes[i]->time;
        const auto saved = fs::last_write_time(fs::path(project_dir_) / "project.json", ec);
        if (!ec) {
            const auto copied = fs::last_write_time(Slot(i) / "copy.json", ec);
            copy.saved_since = !ec && saved > copied;
        }
        found_ = std::move(copy);
        return;
    }
}

Autosave::~Autosave() {
    Wait();
    if (!lock_ || found_ || !time_.empty()) return;
    // Nothing to keep. Damaged copies, or those of a newer version, stay.
    std::error_code ec;
    for (const int i : {0, 1}) if (fs::exists(Slot(i) / "copy.json", ec)) return;
    lock_.reset();
    fs::remove(folder_ / "open.lock", ec);
    fs::remove(folder_, ec);  // only when it is empty
}

std::optional<core::ProjectData> Autosave::Answer(bool restore, uint64_t revision) {
    if (!found_) return std::nullopt;
    std::optional<Copy> copy = std::exchange(found_, std::nullopt);
    if (!restore) {
        Clear();
        return std::nullopt;
    }
    time_ = copy->time;
    written_ = revision;
    return std::move(copy->project);
}

void Autosave::Update(const core::ProjectData& p, uint64_t revision, bool dirty, bool busy, double now, int every) {
    if (!lock_ || found_) return;
    if (writing_.valid() && writing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) Finish();
    if (!dirty) {
        Clear();
        return;
    }
    if (revision == written_ || every <= 0) {
        waiting_since_ = -1;
        return;
    }
    if (waiting_since_ < 0) waiting_since_ = now;
    if (busy || writing_.valid() || now - waiting_since_ < every) return;
    waiting_since_ = -1;
    written_ = revision;
    writing_time_ = Now();
    writing_ = std::async(std::launch::async, [copy = p, slot = Slot(next_), note = Note{++number_, writing_time_}] { return Write(copy, slot, note); });
}

void Autosave::Finish() {
    const std::string error = writing_.get();
    if (error.empty()) {
        time_ = writing_time_;
        next_ = 1 - next_;
        failed_ = false;
        return;
    }
    if (!failed_) error_ = error;
    failed_ = true;
    written_ = 0;  // tries again after the usual time
}

void Autosave::Wait() {
    if (writing_.valid()) Finish();
}

void Autosave::Clear() {
    if (!lock_ || found_) return;
    waiting_since_ = -1;
    if (number_ == 0) return;
    Wait();
    std::error_code ec;
    for (const int i : {0, 1}) fs::remove(Slot(i) / "copy.json", ec);  // from here on they no longer count
    for (const int i : {0, 1}) {
        for (const char* file : {"project.json", "terrain.bin", "project.json.tmp", "terrain.bin.tmp", "copy.json.tmp"}) fs::remove(Slot(i) / file, ec);
        fs::remove(Slot(i), ec);
    }
    number_ = written_ = 0;
    time_.clear();
}

std::string Autosave::CopyTime() const { return time_.size() < 16 ? "" : time_.substr(0, 10) == Now().substr(0, 10) ? time_.substr(11) : time_; }

std::string Autosave::TakeError() { return std::exchange(error_, {}); }

}  // namespace boron::studio
