#include "studio/play.h"

#include "studio/file_dialogs.h"

#include <imgui.h>

#include <algorithm>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace boron::studio {

namespace {

constexpr int kSettleFrames = 4;  // for what a step opens or closes

std::optional<ImGuiKey> KeyNamed(const std::string& name) {
    static const std::pair<const char*, ImGuiKey> kNames[] = {
        {"Ctrl", ImGui::GetIO().ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl}, {"Shift", ImGuiMod_Shift}, {"Alt", ImGuiMod_Alt},
        {"Esc", ImGuiKey_Escape}, {"Enter", ImGuiKey_Enter}, {"Delete", ImGuiKey_Delete}, {"Backspace", ImGuiKey_Backspace}, {"Tab", ImGuiKey_Tab},
        {"Space", ImGuiKey_Space}, {"Up", ImGuiKey_UpArrow}, {"Down", ImGuiKey_DownArrow}, {"Left", ImGuiKey_LeftArrow}, {"Right", ImGuiKey_RightArrow}};
    for (const auto& [known, key] : kNames) if (name == known) return key;
    if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z') return static_cast<ImGuiKey>(ImGuiKey_A + (name[0] - 'A'));
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') return static_cast<ImGuiKey>(ImGuiKey_0 + (name[0] - '0'));
    if (name.size() == 2 && name[0] == 'F' && name[1] >= '1' && name[1] <= '9') return static_cast<ImGuiKey>(ImGuiKey_F1 + (name[1] - '1'));
    return std::nullopt;
}

}  // namespace

struct Player::Input {
    std::mutex mutex;
    std::deque<std::string> lines;
    bool ended = false;
};

std::shared_ptr<Player::Input> Player::MakeInput() { return std::make_shared<Input>(); }

void Player::Add(std::string line) {
    const std::lock_guard lock(input_->mutex);
    input_->lines.push_back(std::move(line));
}

void Player::End() {
    const std::lock_guard lock(input_->mutex);
    input_->ended = true;
}

void Player::ReadStandardInput() {
    // Reading waits for the next line, possibly for ever, so nobody waits for this thread.
    std::thread([input = input_] {
        for (std::string line; std::getline(std::cin, line);) {
            const std::lock_guard lock(input->mutex);
            input->lines.push_back(line);
        }
        const std::lock_guard lock(input->mutex);
        input->ended = true;
    }).detach();
}

void Player::Answer(std::string text) {
    answer_ = std::move(text);
    std::cout << answer_ << std::endl;
}

std::optional<std::string> Player::TakeShot() { return std::exchange(shot_, std::nullopt); }

std::string Player::Begin(std::string_view line) {
    std::istringstream in{std::string(line)};
    std::string name, rest;
    in >> name;
    const auto numbers = [&](size_t count) {
        std::vector<float> out;
        for (float v = 0; out.size() < count && in >> v;) out.push_back(v);
        return out.size() == count ? out : std::vector<float>{};
    };
    const auto text = [&] {
        std::getline(in >> std::ws, rest);
        return rest;
    };
    const auto move = [this](float x, float y) { frames_.push_back([x, y] { ImGui::GetIO().AddMousePosEvent(x, y); }); };
    const auto button = [this](int which, bool down) { frames_.push_back([which, down] { ImGui::GetIO().AddMouseButtonEvent(which, down); }); };

    if (name == "click" || name == "double" || name == "right" || name == "move") {
        const auto at = numbers(2);
        if (at.empty()) return "needs X and Y";
        move(at[0], at[1]);
        move(at[0], at[1]);  // a frame to notice what is below the mouse
        const int which = name == "right" ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
        for (int i = name == "move" ? 0 : name == "double" ? 2 : 1; i > 0; --i) {
            button(which, true);
            button(which, false);
        }
    } else if (name == "drag") {
        const auto at = numbers(4);
        if (at.empty()) return "needs X and Y of both ends";
        constexpr int kSteps = 12;
        move(at[0], at[1]);
        move(at[0], at[1]);
        button(ImGuiMouseButton_Left, true);
        for (int i = 1; i <= kSteps; ++i) {
            const float t = static_cast<float>(i) / kSteps;
            move(at[0] + (at[2] - at[0]) * t, at[1] + (at[3] - at[1]) * t);
        }
        move(at[2], at[3]);
        button(ImGuiMouseButton_Left, false);
    } else if (name == "scroll") {
        const auto at = numbers(3);
        if (at.empty()) return "needs X, Y and lines";
        move(at[0], at[1]);
        frames_.push_back([lines = at[2]] { ImGui::GetIO().AddMouseWheelEvent(0, lines); });
    } else if (name == "key") {
        std::vector<ImGuiKey> keys;
        std::istringstream parts(text());
        for (std::string part; std::getline(parts, part, '+');) {
            const auto key = KeyNamed(part);
            if (!key) return "does not know the key " + part;
            keys.push_back(*key);
        }
        if (keys.empty()) return "needs a key";
        for (const bool down : {true, false}) {
            frames_.push_back([keys, down] { for (const ImGuiKey key : keys) ImGui::GetIO().AddKeyEvent(key, down); });
        }
    } else if (name == "type") {
        frames_.push_back([words = text()] { ImGui::GetIO().AddInputCharactersUTF8(words.c_str()); });
    } else if (name == "wait") {
        const auto seconds = numbers(1);
        if (seconds.empty() || seconds[0] < 0) return "needs seconds";
        until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int64_t>(seconds[0] * 1000));
    } else if (name == "shot") {
        if (text().empty()) return "needs a file";
        frames_.push_back([this, file = rest] { shot_ = file; });
        frames_.push_back([] {});  // answers once it is saved
        return {};
    } else if (name == "drop" || name == "pick") {
        if (text().empty()) return "needs a file";
        if (name == "pick") FileDialogs::AnswerNext(rest);
        else frames_.push_back([this, file = rest] { if (on_drop) on_drop(file); });
    } else {
        return "is not a step";
    }
    for (int i = 0; i < kSettleFrames; ++i) frames_.push_back([] {});
    return {};
}

bool Player::BeforeFrame() {
    if (std::chrono::steady_clock::now() < until_) return true;
    if (!frames_.empty()) {
        const auto next = std::move(frames_.front());
        frames_.pop_front();
        next();
        return true;
    }
    if (!step_.empty()) Answer("ok " + std::exchange(step_, {}));
    {
        const std::lock_guard lock(input_->mutex);
        if (input_->lines.empty()) return !input_->ended;
        step_ = std::move(input_->lines.front());
        input_->lines.pop_front();
    }
    if (step_.empty() || step_[0] == '#') {  // a note
        step_.clear();
        return true;
    }
    if (step_ == "quit") return false;
    if (const std::string problem = Begin(step_); !problem.empty()) {
        frames_.clear();
        Answer("error " + std::exchange(step_, {}) + ": " + problem);
    }
    return true;
}

}  // namespace boron::studio
