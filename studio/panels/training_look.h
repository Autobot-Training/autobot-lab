#pragma once

#include "core/training.h"
#include "studio/ui/components.h"

#include <optional>
#include <string>

namespace boron::studio {

// How trainings are described, the same everywhere.
struct StateLook {
    const char* text;
    ui::ChipTone tone;
};
StateLook LookOf(core::TrainingState state);
std::string TimeText(double seconds);              // "2 h 5 min"
std::string ScoreText(double score);               // "+26.1"
std::string GoalsText(double share);               // "40 %"

// The state in a few words that make sense anywhere: "Training", "Training Paused", "Training Failed".
std::string TrainingLabel(core::TrainingState state);

// Time, episodes, scores and goals, as rows.
void TrainingNumbers(const core::TrainingStatus& status);
void SpeedRow(const core::TrainingStatus& status);  // nothing once it has ended

// "Pause" or "Resume", and "Stop". `asked` is the command on its way, until the training has done it.
// Returns what was clicked.
std::optional<core::TrainingCommand> TrainingButtons(core::TrainingState state, std::optional<core::TrainingCommand> asked,
                                                     ui::ButtonSize size = ui::ButtonSize::Md);
// Whether a training in this state has done what was asked.
bool HasDone(core::TrainingCommand asked, core::TrainingState state);

}  // namespace boron::studio
