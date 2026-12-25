#include "studio/file_dialogs.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>

#include <cstdio>
#include <string_view>

namespace boron::studio {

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

namespace {
std::optional<std::string> next_answer;  // only used by the UI thread
}

void FileDialogs::AnswerNext(std::string path) { next_answer = std::move(path); }
std::optional<std::string> FileDialogs::TakeAnswer() { return std::exchange(next_answer, std::nullopt); }

bool FileDialogs::Answered(int tag) {
    auto path = TakeAnswer();
    if (!path) return false;
    const std::lock_guard lock(queue_->mutex);
    queue_->results.push_back({tag, std::move(*path), {}});
    return true;
}

void FileDialogs::OpenFile(SDL_Window* window, int tag, Filters filters, std::string start_dir) {
    if (Answered(tag)) return;
    auto* r = MakeRequest(tag, std::move(filters), std::move(start_dir));
    SDL_ShowOpenFileDialog(OnFinished, r, window, r->sdl_filters.data(),
                           static_cast<int>(r->sdl_filters.size()), r->Location(), false);
}

void FileDialogs::OpenFolder(SDL_Window* window, int tag, std::string start_dir) {
    if (Answered(tag)) return;
    auto* r = MakeRequest(tag, {}, std::move(start_dir));
    SDL_ShowOpenFolderDialog(OnFinished, r, window, r->Location(), false);
}

void FileDialogs::SaveFile(SDL_Window* window, int tag, Filters filters, std::string default_path) {
    if (Answered(tag)) return;
    auto* r = MakeRequest(tag, std::move(filters), std::move(default_path));
    SDL_ShowSaveFileDialog(OnFinished, r, window, r->sdl_filters.data(),
                           static_cast<int>(r->sdl_filters.size()), r->Location());
}

std::vector<FileDialogs::Result> FileDialogs::Poll() {
    const std::lock_guard lock(queue_->mutex);
    return std::exchange(queue_->results, {});
}

std::string FolderUrl(const std::filesystem::path& folder) {
    std::string out = "file://";
    const auto path = folder.generic_u8string();
    if (!path.starts_with(u8'/')) out += '/';  // C:/...
    for (const char8_t c : path) {
        const auto byte = static_cast<unsigned char>(c);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || std::string_view("/:._-~").find(static_cast<char>(byte)) != std::string_view::npos;
        char text[4];
        std::snprintf(text, sizeof(text), plain ? "%c" : "%%%02X", byte);
        out += text;
    }
    return out;
}

std::string ShowFolder(const std::filesystem::path& folder) { return SDL_OpenURL(FolderUrl(folder).c_str()) ? std::string() : SDL_GetError(); }

}  // namespace boron::studio
