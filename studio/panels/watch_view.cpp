#include "studio/panels/watch_view.h"

#include "core/text.h"
#include "studio/app_config.h"
#include "studio/panels/training_look.h"

#include <algorithm>
#include <array>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;
using core::TrainingState;

namespace {

constexpr std::array<int, 4> kCounts = {1, 2, 4, 8};
static_assert(kCounts.back() <= Viewport::kMaxViews);
constexpr float kEdge = 6.0f;

// Why a view is still empty.
const char* EmptyText(TrainingState state) {
    switch (state) {
        case TrainingState::Starting: return Word("watching.starting");
        case TrainingState::Running: return Word("watching.waiting");
        case TrainingState::Paused: return Word("watching.paused");
        default: return Word("watching.not_recorded");
    }
}

// Moving pictures look like a training that goes on.
const char* ReplayNote(TrainingState state) {
    if (state == TrainingState::Paused) return Word("watching.paused_bar");
    return state > TrainingState::Paused ? Word("watching.ended_bar") : nullptr;
}

struct Outcome {
    const char* text;
    ChipTone tone;
};
Outcome OutcomeOf(core::EpisodeEnd end) {
    if (end == core::EpisodeEnd::Goal) return {Word("blueprint.goal"), ChipTone::Green};
    if (core::IsCrash(end)) return {Word("touch_rule.crash"), ChipTone::Red};
    return {Word("watching.time_up"), ChipTone::Amber};
}

}  // namespace

void WatchView::Render(const core::Training& training, Viewport& viewport, AppConfigManager& config, bool entering) {
    const bool fresh = session_.Open(training);
    if (fresh) {
        ++scene_;
        enlarged_.reset();
    }
    // More views than there are robots, best and worst would only repeat.
    const size_t useful = training.options.robots + 2;
    size_t count = static_cast<size_t>(config.TrainViews());
    while (count > useful) count /= 2;
    session_.SetViews(count);
    if (enlarged_ && *enlarged_ >= count) enlarged_.reset();
    if (fresh || entering) viewport.StartWatching(session_.Project(), session_.StartPoses());
    session_.Advance(static_cast<double>(ImGui::GetIO().DeltaTime));

    Bar(training, viewport, config);
    if (!session_.Error().empty()) {
        Notice(NoticeTone::Error, Say("watching.failed", {{"error", session_.Error()}}));
        return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos(), area = ImGui::GetContentRegionAvail();
    const size_t shown = enlarged_ ? 1 : session_.Views();
    const auto [columns, rows] = GridFor(shown, area);
    constexpr float kLine = 1.0f;
    const float w = std::floor((area.x - kLine * static_cast<float>(columns - 1)) / static_cast<float>(columns));
    const float h = std::floor((area.y - kLine * static_cast<float>(rows - 1)) / static_cast<float>(rows));
    if (w < 1 || h < 1) return;
    auto enlarge = enlarged_;  // only once all are drawn
    for (size_t i = 0; i < shown; ++i) {
        const auto column = static_cast<float>(i % columns), row = static_cast<float>(i / columns);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + column * (w + kLine), origin.y + row * (h + kLine)));
        const size_t view = enlarged_.value_or(i);
        ImGui::PushID(static_cast<int>(view));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgViewport);
        ImGui::BeginChild("##robot", ImVec2(w, h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleColor();
        if (One(training, viewport, view, static_cast<int>(i)) && session_.Views() > 1) enlarge = enlarged_ ? std::nullopt : std::optional(view);
        ImGui::EndChild();
        ImGui::PopID();
    }
    enlarged_ = enlarge;
}

void WatchView::Bar(const core::Training& training, Viewport& viewport, AppConfigManager& config) {
    static constexpr std::array<std::string_view, 4> kCountNames = {"1", "2", "4", "8"};
    static constexpr std::array<std::string_view, 4> kSpeedNames = {"0.5x", "1x", "2x", "4x"};
    static constexpr std::array<float, 4> kSpeeds = {0.5f, 1.0f, 2.0f, core::kMaxWatchSpeed};
    const BarArea bar = DrawBar(tokens::BlueprintBarHeight);
    ImGui::SetCursorScreenPos(ImVec2(bar.min.x + tokens::SpaceMd, bar.CenterY(MeasureText(TextVariant::Control, "1").y + 10)));
    ControlRow("##watch_bar", {
        [&] { Text(TextVariant::Label, TextTone::Secondary, Word("watching.on_screen")); },
        [&] {
            size_t choices = kCounts.size();
            while (choices > 1 && static_cast<size_t>(kCounts[choices - 1]) > training.options.robots + 2) --choices;
            int chosen = static_cast<int>(std::find(kCounts.begin(), kCounts.end(), static_cast<int>(session_.Views())) - kCounts.begin());
            if (enlarged_) chosen = -1;
            if (FilterPills("##count", std::span(kCountNames).first(choices), &chosen)) {
                enlarged_.reset();
                config.SetTrainViews(kCounts[static_cast<size_t>(chosen)]);
            }
        },
        [&] {
            if (Button(session_.playing ? Word("watching.hold") : Word("common.play"), {.size = ButtonSize::Sm, .tooltip = Word("watching.hold_tip")})) {
                session_.playing = !session_.playing;
            }
        },
        [&] {
            int speed = static_cast<int>(std::find(kSpeeds.begin(), kSpeeds.end(), session_.speed) - kSpeeds.begin());
            if (FilterPills("##speed", kSpeedNames, &speed)) session_.speed = kSpeeds[static_cast<size_t>(speed)];
        },
        [&] { ToggleButton(Word("common.follow"), &viewport.follow, ButtonSize::Sm); },
        [&] { if (enlarged_ && Button(Word("watching.show_all"), {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) enlarged_.reset(); },
        [&] { if (const char* note = ReplayNote(training.status.state)) Chip(note, ChipTone::Amber); },
    }, tokens::SpaceMd);
    ImGui::SetCursorScreenPos(bar.Below());
}

void WatchView::Picker(const core::Training& training, size_t view) {
    std::vector<uint32_t> ids = {core::kBestEpisode, core::kWorstEpisode};
    for (uint32_t id = 1; id <= training.options.robots; ++id) ids.push_back(id);
    std::vector<std::string> names;
    for (const uint32_t id : ids) names.push_back(WatchName(id));
    std::vector<SearchMenuItem> items;
    for (size_t i = 0; i < ids.size(); ++i) {
        items.push_back({names[i], i < 2 ? Word("watching.lately") : Word("watching.by_id"), i == 0 ? Word("watching.highest") : i == 1 ? Word("watching.lowest") : ""});
    }
    if (const int picked = SearchMenu(Word("watching.search"), items, &search_); picked >= 0) session_.Show(view, ids[static_cast<size_t>(picked)]);
}

bool WatchView::One(const core::Training& training, Viewport& viewport, size_t view, int slot) {
    const ImVec2 origin = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    const bool double_clicked = viewport.WatchFrame(session_.Project(), scene_ | (uint64_t{1} << 63), session_.Poses(view), slot);

    const auto& now = session_.At(view);
    ImGui::SetCursorScreenPos(ImVec2(origin.x + kEdge, origin.y + kEdge));
    if (Button((WatchName(now.id) + "##pick").c_str(), {.size = ButtonSize::Sm, .tooltip = Word("watching.choose")})) ImGui::OpenPopup("##who");
    MenuPopup("##who", [&] { Picker(training, view); });

    if (!now.episode) {
        const char* text = EmptyText(training.status.state);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + kEdge, origin.y + size.y - MeasureText(TextVariant::Label, text).y - tokens::PlaybackBarHeight - 2));
        Text(TextVariant::Label, TextTone::Secondary, text);
        return double_clicked;
    }
    const core::Episode& e = *now.episode;
    const Outcome outcome = OutcomeOf(e.end);
    const std::string result = std::string(outcome.text) + " " + ScoreText(e.score);
    const float chip_w = MeasureText(TextVariant::MonoChip, result).x + 12;
    ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - chip_w - kEdge, origin.y + kEdge + 2));
    Chip(result, outcome.tone);

    std::string about = Say("watching.episode", {{"number", GroupedNumber(static_cast<int64_t>(e.number))}});
    if (now.id >= core::kWorstEpisode) about = WatchName(e.robot) + ", " + about;
    const float text_h = MeasureText(TextVariant::Label, about).y;
    ImGui::SetCursorScreenPos(ImVec2(origin.x + kEdge, origin.y + size.y - tokens::PlaybackBarHeight - text_h - 2));
    Text(TextVariant::Label, TextTone::Secondary, about);
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + size.y - tokens::PlaybackBarHeight));
    double at = now.at;
    if (PlaybackBar("##playback", &at, e.Seconds())) session_.Seek(view, at);
    return double_clicked;
}

}  // namespace boron::studio
