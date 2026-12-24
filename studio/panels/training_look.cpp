#include "studio/panels/training_look.h"

#include <cstdio>

namespace boron::studio {

using namespace ui;
using core::TrainingCommand;
using core::TrainingState;

StateLook LookOf(TrainingState state) {
    switch (state) {
        case TrainingState::Starting: return {"Starting", ChipTone::Blue};
        case TrainingState::Running: return {"Training", ChipTone::Green};
        case TrainingState::Paused: return {"Paused", ChipTone::Amber};
        case TrainingState::Stopped: return {"Stopped", ChipTone::Neutral};
        case TrainingState::TimeUp: return {"Time Is Up", ChipTone::Neutral};
        case TrainingState::Failed: return {"Failed", ChipTone::Red};
        case TrainingState::Interrupted: break;
    }
    return {"Interrupted", ChipTone::Amber};
}

std::string TimeText(double seconds) {
    const auto s = static_cast<long long>(seconds);
    if (s >= 3600) return std::to_string(s / 3600) + " h " + std::to_string(s / 60 % 60) + " min";
    if (s >= 60) return std::to_string(s / 60) + " min " + std::to_string(s % 60) + " s";
    return std::to_string(s) + " s";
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
    if (state == TrainingState::Running) return "Training";
    if (state == TrainingState::TimeUp) return "Training Finished";
    return std::string("Training ") + LookOf(state).text;
}

void TrainingNumbers(const core::TrainingStatus& s) {
    PropertyValue("Time", TimeText(s.active_seconds));
    PropertyValue("Episodes", GroupedNumber(static_cast<int64_t>(s.episodes)));
    PropertyValue("Average Score", s.episodes ? ScoreText(s.recent_score) : "-");
    PropertyValue("Reached the Goal", s.episodes ? GoalsText(s.recent_goals) : "-");
    if (s.has_best) PropertyValue("Best Saved Score", ScoreText(s.best_score), tokens::Success);
}

void SpeedRow(const core::TrainingStatus& s) {
    if (s.state != TrainingState::Running) return;
    char text[48];
    std::snprintf(text, sizeof(text), "%.0fx real time", s.times_real_time);
    PropertyValue("Speed", text);
}

std::optional<TrainingCommand> TrainingButtons(TrainingState state, std::optional<TrainingCommand> asked, ButtonSize size) {
    std::optional<TrainingCommand> clicked;
    const bool stopping = asked == TrainingCommand::Stop;
    ControlRow("##training_actions", {
        [&] {
            if (state == TrainingState::Paused) {
                if (Button("Resume", {.variant = ButtonVariant::Primary, .size = size, .disabled = asked.has_value()})) clicked = TrainingCommand::Run;
            } else if (Button(asked == TrainingCommand::Pause ? "Pausing..." : "Pause",
                              {.size = size, .disabled = asked.has_value() || state == TrainingState::Starting})) {
                clicked = TrainingCommand::Pause;
            }
        },
        [&] {
            if (Button(stopping ? "Saving..." : "Stop", {.variant = ButtonVariant::Danger, .size = size, .disabled = stopping,
                                                         .tooltip = "Saves a checkpoint, so you can go on later"})) clicked = TrainingCommand::Stop;
        }});
    return clicked;
}

bool HasDone(TrainingCommand asked, TrainingState state) {
    return state > TrainingState::Paused || (asked == TrainingCommand::Pause && state == TrainingState::Paused) ||
           (asked == TrainingCommand::Run && state == TrainingState::Running);
}

}  // namespace boron::studio
