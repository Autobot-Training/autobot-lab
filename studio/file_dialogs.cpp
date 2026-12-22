#include "studio/file_dialogs.h"

#include <SDL3/SDL_error.h>

namespace autobot::studio {

// Owns every string SDL needs until the callback runs, which frees it.
struct FileDialogs::Request {
    std::shared_ptr<Queue> queue;
    int tag = 0;
    Filters filters;
    std::vector<SDL_DialogFileFilter> sdl_filters;
    std::string location;

    const char* Location() const { return location.empty() ? nullptr : location.c_str(); }
};

FileDialogs::Request* FileDialogs::MakeRequest(int tag, Filters filters, std::string location) {
    auto* r = new Request{queue_, tag, std::move(filters), {}, std::move(location)};
    for (const auto& [name, pattern] : r->filters) {
        r->sdl_filters.push_back({name.c_str(), pattern.c_str()});
    }
    return r;
}

void SDLCALL FileDialogs::OnFinished(void* userdata, const char* const* files, int) {
    const std::unique_ptr<Request> r(static_cast<Request*>(userdata));
    Result result{r->tag, {}, {}};
    if (!files) {
        result.error = SDL_GetError();
    } else if (files[0]) {
        result.path = files[0];
    } else {
        return;
    }
    const std::lock_guard lock(r->queue->mutex);
    r->queue->results.push_back(std::move(result));
}

void FileDialogs::OpenFile(SDL_Window* window, int tag, Filters filters, std::string start_dir) {
    auto* r = MakeRequest(tag, std::move(filters), std::move(start_dir));
    SDL_ShowOpenFileDialog(OnFinished, r, window, r->sdl_filters.data(),
                           static_cast<int>(r->sdl_filters.size()), r->Location(), false);
}

void FileDialogs::OpenFolder(SDL_Window* window, int tag, std::string start_dir) {
    auto* r = MakeRequest(tag, {}, std::move(start_dir));
    SDL_ShowOpenFolderDialog(OnFinished, r, window, r->Location(), false);
}

void FileDialogs::SaveFile(SDL_Window* window, int tag, Filters filters, std::string default_path) {
    auto* r = MakeRequest(tag, std::move(filters), std::move(default_path));
    SDL_ShowSaveFileDialog(OnFinished, r, window, r->sdl_filters.data(),
                           static_cast<int>(r->sdl_filters.size()), r->Location());
}

std::vector<FileDialogs::Result> FileDialogs::Poll() {
    const std::lock_guard lock(queue_->mutex);
    return std::exchange(queue_->results, {});
}

}  // namespace autobot::studio
