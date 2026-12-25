#pragma once

#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace boron::studio {

// Uses the studio the way a person would, for ai/TESTPAD.md: `boron_studio --play` keeps its window hidden and
// reads one step per line. When a step is done, it answers "ok" and the step, or "error" and the reason.
//   click X Y, double X Y, right X Y, move X Y, drag X1 Y1 X2 Y2, scroll X Y LINES
//   key Ctrl+Shift+Z, type TEXT, wait SECONDS, shot FILE.bmp, quit
//   drop FILE   as if dropped on the window
//   pick FILE   answers the next file or folder window of the system
// Ctrl is Cmd on a Mac, as in Boron's menus. Places are in the points of a picture made with `shot`.
class Player {
public:
    std::function<void(const std::filesystem::path&)> on_drop;

    // Call before each frame. Returns false when it is over.
    bool BeforeFrame();
    // Where to save a picture of the frame that was just drawn.
    std::optional<std::string> TakeShot();

    void ReadStandardInput();          // in the background
    void Add(std::string line);        // one step
    void End();                        // no more steps
    const std::string& LastAnswer() const noexcept { return answer_; }

private:
    struct Input;
    // Queues what the step does, one entry per frame. Returns what is wrong with it.
    std::string Begin(std::string_view line);
    void Answer(std::string text);

    std::shared_ptr<Input> input_ = MakeInput();
    static std::shared_ptr<Input> MakeInput();
    std::deque<std::function<void()>> frames_;
    std::chrono::steady_clock::time_point until_;
    std::string step_, answer_;
    std::optional<std::string> shot_;
};

}  // namespace boron::studio
