#pragma once

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_video.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace boron::studio {

// Opens a folder in Finder, Explorer or the like. Returns what went wrong, or nothing.
std::string ShowFolder(const std::filesystem::path& folder);
// Its address for that: "file:///C:/My%20Robot".
std::string FolderUrl(const std::filesystem::path& folder);

// Native file pickers. SDL may call back from another thread, so results are queued and polled
// from the UI thread. The queue outlives this object if a dialog is still open.
class FileDialogs {
public:
    using Filters = std::vector<std::pair<std::string, std::string>>;  // {"glTF binary", "glb"}

    struct Result {
        int tag = 0;
        std::string path;
        std::string error;
    };

    void OpenFile(SDL_Window* window, int tag, Filters filters, std::string start_dir);
    void OpenFolder(SDL_Window* window, int tag, std::string start_dir);
    void SaveFile(SDL_Window* window, int tag, Filters filters, std::string default_path);

    // Completed dialogs since the last call. Cancelled ones are not reported.
    std::vector<Result> Poll();

    // The next dialog, of any kind, does not open but gives this path. For --play.
    static void AnswerNext(std::string path);
    static std::optional<std::string> TakeAnswer();

private:
    struct Queue {
        std::mutex mutex;
        std::vector<Result> results;
    };
    struct Request;

    Request* MakeRequest(int tag, Filters filters, std::string location);
    bool Answered(int tag);
    static void SDLCALL OnFinished(void* userdata, const char* const* files, int filter);

    std::shared_ptr<Queue> queue_ = std::make_shared<Queue>();
};

}  // namespace boron::studio
