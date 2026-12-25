#pragma once

#include "core/process.h"
#include "core/scene_data.h"

#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>

namespace boron::studio {

// A copy of the unsaved changes of one open project, for when the studio ends without saving. It lies in Boron's
// own folder, so the project only changes when the user saves, and packages never contain it.
//   Two copies take turns. While one is written the other stays, so there is always a whole one.
//   The folder is locked while the project is open. A second window with the same project keeps no copy.
class Autosave {
public:
    struct Copy {
        core::ProjectData project;
        std::string time;          // 2026-12-24 14:05
        bool saved_since = false;  // the project itself was saved after this copy
    };

    // `opened` is the project as it was saved. Finds what an earlier run left behind.
    Autosave(const std::filesystem::path& folder, const core::ProjectData& opened);
    ~Autosave();  // the copy stays, unless Clear() was called
    Autosave(const Autosave&) = delete;
    Autosave& operator=(const Autosave&) = delete;

    // Changes that were never saved. Until Answer() nothing is written or deleted.
    const std::optional<Copy>& Found() const noexcept { return found_; }
    // Restore: hands over the copy, which also stays on disk until the next save. Otherwise deletes it.
    std::optional<core::ProjectData> Answer(bool restore, uint64_t revision);

    // Call often. Writes in the background once changes are `every` seconds old, 0 = never. Waits while `busy`,
    // for example during a drag. `now` in seconds, from any start.
    void Update(const core::ProjectData& p, uint64_t revision, bool dirty, bool busy, double now, int every);
    // The changes were saved, or the user does not want them.
    void Clear();

    bool OpenElsewhere() const noexcept { return !lock_ && !failed_; }
    // Of the copy on disk, such as 14:05. Empty = there is none.
    std::string CopyTime() const;
    // Why writing failed, once until it works again.
    std::string TakeError();
    void Wait();  // for the writing to end

private:
    std::filesystem::path Slot(int i) const { return folder_ / (i ? "b" : "a"); }
    void Finish();

    std::filesystem::path folder_;
    std::string project_dir_;
    std::unique_ptr<core::FileLock> lock_;
    std::optional<Copy> found_;
    std::future<std::string> writing_;  // its error
    std::string writing_time_, time_, error_;
    bool failed_ = false;
    int next_ = 0;            // the slot to write next
    uint64_t number_ = 0;     // counts up with every copy
    uint64_t written_ = 0;    // revision
    double waiting_since_ = -1;
};

}  // namespace boron::studio
