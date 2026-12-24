#include "studio/panels/running_trainings.h"

#include "studio/panels/training_look.h"

namespace boron::studio {

using namespace ui;
using core::TrainingState;

void RunningTrainings::Refresh() {
    next_refresh_ = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    shown_ = core::FindTrainings(root_);
    std::erase_if(shown_, [&](const core::Training& t) {
        return !t.Active() && (t.status.state == TrainingState::Stopped || now - t.status.updated > 24 * 3600);
    });
    std::erase_if(asked_, [&](const auto& asked) {
        for (const auto& t : shown_) if (t.folder == asked.first) return HasDone(asked.second, t.status.state);
        return true;
    });
}

std::string RunningTrainings::Render() {
    if (std::chrono::steady_clock::now() >= next_refresh_) Refresh();
    if (shown_.empty()) return {};
    std::string watch;
    CardBox("##trainings", "Trainings in the Background", [&] {
        for (const auto& t : shown_) {
            const auto& s = t.status;
            const StateLook look = LookOf(s.state);
            std::string about = s.state == TrainingState::Failed ? s.error : TimeText(s.active_seconds) + ", " + std::to_string(t.options.robots) + " instances";
            if (s.episodes && s.state != TrainingState::Failed) {
                about = "Score " + ScoreText(s.recent_score) + ", reached the goal " + GoalsText(s.recent_goals) + ", " + about;
            }
            const std::string id = t.folder.filename().string();
            ImGui::PushID(id.c_str());
            ActionRow("##training", {.title = t.options.project_name, .detail = about, .chip = look.text, .tone = look.tone}, [&] {
                ControlRow("##row", {
                    [&] {
                        if (Button(t.Active() ? "Watch" : "Open", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm,
                                   .tooltip = "Opens the project in Train mode"})) watch = t.options.project_dir;
                    },
                    [&] {
                        if (!t.Active()) return;
                        const auto asked = asked_.find(t.folder);
                        if (const auto clicked = TrainingButtons(s.state, asked == asked_.end() ? std::nullopt : std::optional(asked->second), ButtonSize::Sm)) {
                            error_.clear();
                            if (core::SendCommand(t.folder, *clicked, error_)) asked_[t.folder] = *clicked;
                        }
                    }});
            });
            ImGui::PopID();
        }
        if (!error_.empty()) Notice(NoticeTone::Error, error_);
    });
    Gap(tokens::SpaceLg);
    return watch;
}

}  // namespace boron::studio
