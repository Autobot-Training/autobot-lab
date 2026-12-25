#include "studio/panels/training_look.h"

#include "core/text.h"

#include <cstdio>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;
using core::TrainingCommand;
using core::TrainingState;

StateLook LookOf(TrainingState state) {
    switch (state) {
        case TrainingState::Starting: return {Word("training.state.starting"), ChipTone::Blue};
        case TrainingState::Running: return {Word("card.training"), ChipTone::Green};
        case TrainingState::Paused: return {Word("training.state.paused"), ChipTone::Amber};
        case TrainingState::Stopped: return {Word("training.state.stopped"), ChipTone::Neutral};
        case TrainingState::TimeUp: return {Word("training.state.time_up"), ChipTone::Neutral};
        case TrainingState::Failed: return {Word("training.state.failed"), ChipTone::Red};
        case TrainingState::Interrupted: break;
    }
    return {Word("training.state.interrupted"), ChipTone::Amber};
}

std::string TimeText(double seconds) {
    const auto s = static_cast<long long>(seconds);
    if (s >= 3600) return Say("time.hours", {{"hours", s / 3600}, {"minutes", s / 60 % 60}});
    if (s >= 60) return Say("time.minutes", {{"minutes", s / 60}, {"seconds", s % 60}});
    return Say("time.seconds", {{"seconds", s}});
}

std::string ScoreText(double score) {
    char text[48];
    std::snprintf(text, sizeof(text), "%+.1f", score);
    return std::string(text) == "-0.0" || std::string(text) == "+0.0" ? "0.0" : text;
}

std::string GoalsText(double share) {
    char text[48];
    std::snprintf(text, sizeof(text), "%.0f %%", 100 * share);
    return text;
}

std::string TrainingLabel(TrainingState state) {
    if (state == TrainingState::Running) return Word("card.training");
    if (state == TrainingState::TimeUp) return Word("training.state.finished");
    return Say("training.state.title", {{"state", LookOf(state).text}});
}

void TrainingNumbers(const core::TrainingStatus& s) {
    PropertyValue(Word("training.time"), TimeText(s.active_seconds));
    PropertyValue(Word("training.episodes"), GroupedNumber(static_cast<int64_t>(s.episodes)));
    PropertyValue(Word("field.average_score"), s.episodes ? ScoreText(s.recent_score) : "-");
    PropertyValue(Word("field.reached_goal"), s.episodes ? GoalsText(s.recent_goals) : "-");
    if (s.has_best) PropertyValue(Word("training.best_saved"), ScoreText(s.best_score), tokens::Success);
}

void SpeedRow(const core::TrainingStatus& s) {
    if (s.state > TrainingState::Paused) return;
    if (s.state != TrainingState::Running) return PropertyValue(Word("field.speed"), "-");  // so that the buttons below stay in place
    char text[48];
    std::snprintf(text, sizeof(text), "%.0f", s.times_real_time);
    PropertyValue(Word("field.speed"), Say("common.real_time", {{"times", text}}));
}

std::optional<TrainingCommand> TrainingButtons(TrainingState state, std::optional<TrainingCommand> asked, ButtonSize size) {
    std::optional<TrainingCommand> clicked;
    const bool stopping = asked == TrainingCommand::Stop;
    // As wide as the longest text each one can have, so that they stay in place while they change.
    const auto widest = [&](std::initializer_list<const char*> texts) {
        float width = 0;
        for (const char* text : texts) width = std::max(width, ui::ButtonWidth(text, size));
        return width;
    };
    const float first = widest({Word("common.pause"), Word("training.pausing"), Word("training.resume")});
    const float second = widest({Word("training.stop"), Word("training.saving")});
    ControlRow("##training_actions", {
        [&] {
            if (state == TrainingState::Paused) {
                if (Button(Word("training.resume"), {.variant = ButtonVariant::Primary, .size = size, .disabled = asked.has_value(), .width = first})) clicked = TrainingCommand::Run;
            } else if (Button(asked == TrainingCommand::Pause ? Word("training.pausing") : Word("common.pause"),
                              {.size = size, .disabled = asked.has_value() || state == TrainingState::Starting, .width = first})) {
                clicked = TrainingCommand::Pause;
            }
        },
        [&] {
            if (Button(stopping ? Word("training.saving") : Word("training.stop"), {.variant = ButtonVariant::Danger, .size = size, .disabled = stopping, .width = second,
                                                         .tooltip = Word("training.stop_tip")})) clicked = TrainingCommand::Stop;
        }});
    return clicked;
}

bool HasDone(TrainingCommand asked, TrainingState state) {
    return state > TrainingState::Paused || (asked == TrainingCommand::Pause && state == TrainingState::Paused) ||
           (asked == TrainingCommand::Run && state == TrainingState::Running);
}

}  // namespace boron::studio
