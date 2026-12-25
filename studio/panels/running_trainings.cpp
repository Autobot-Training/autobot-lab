#include "studio/panels/running_trainings.h"

#include "core/text.h"
#include "studio/panels/training_look.h"

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;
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
    CardBox("##trainings", Word("training.background.title"), [&] {
        for (const auto& t : shown_) {
            const auto& s = t.status;
            const StateLook look = LookOf(s.state);
            std::string about = s.state == TrainingState::Failed ? s.error : Say("training.background.about", {{"time", TimeText(s.active_seconds)}, {"count", t.options.robots}});
            if (s.episodes && s.state != TrainingState::Failed) {
                about = Say("training.background.score", {{"score", ScoreText(s.recent_score)}, {"goals", GoalsText(s.recent_goals)}, {"about", about}});
            }
            const std::string id = t.folder.filename().string();
            ImGui::PushID(id.c_str());
            ActionRow("##training", {.title = t.options.project_name, .detail = about, .chip = look.text, .tone = look.tone}, [&] {
                ControlRow("##row", {
                    [&] {
                        if (Button(t.Active() ? Word("training.background.watch") : Word("training.background.open"), {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm,
                                   .tooltip = Word("training.background.open_tip")})) watch = t.options.project_dir;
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
