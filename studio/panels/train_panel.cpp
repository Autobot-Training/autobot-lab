#include "studio/panels/train_panel.h"

#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/ui/components.h"

#include <algorithm>
#include <cstdio>

namespace boron::studio {

using namespace ui;
using core::TrainingCommand;
using core::TrainingState;

namespace {

std::string Decimal(double value, const char* format) {
    char text[48];
    std::snprintf(text, sizeof(text), format, value);
    return text;
}

std::string TimeText(double seconds) {
    const auto s = static_cast<long long>(seconds);
    if (s >= 3600) return std::to_string(s / 3600) + " h " + std::to_string(s / 60 % 60) + " min";
    if (s >= 60) return std::to_string(s / 60) + " min " + std::to_string(s % 60) + " s";
    return std::to_string(s) + " s";
}

struct StateLook {
    const char* text;
    ChipTone tone;
};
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

}  // namespace

void TrainPanel::Refresh(const Editor& ed) {
    next_refresh_ = Clock::now() + std::chrono::milliseconds(500);
    training_ = core::ReadTraining(core::TrainingFolder(trainings_, ed.project.project_dir));
    if (training_ && !training_->Active()) {
        asked_.reset();
        go_on_problem_ = core::GoOnProblem(trainings_, ed.project, ed.project.project_dir);
    } else if (training_ && asked_) {
        const bool done = (*asked_ == TrainingCommand::Pause && training_->status.state == TrainingState::Paused) ||
                          (*asked_ == TrainingCommand::Run && training_->status.state == TrainingState::Running);
        if (done) asked_.reset();
    }
}

bool TrainPanel::Start(const Editor& ed, AppConfigManager& config, bool go_on) {
    error_.clear();
    const auto* python = config.Python().Active();
    if (!python) {
        error_ = "Training needs a Python with PyTorch.";
        return false;
    }
    const core::TrainingOptions options{.project_name = ed.project.name, .project_dir = ed.project.project_dir, .python = python->path.string(),
                                        .robots = ed.project.sim.parallel_instances, .low_priority = ed.project.sim.ui_friendly_priority, .go_on = go_on};
    const bool started = core::StartTraining(trainings_, ProgramFile("boron_trainer"), ed.project, options, error_);
    Refresh(ed);
    return started;
}

void TrainPanel::Send(TrainingCommand command) {
    if (!training_) return;
    error_.clear();
    if (core::SendCommand(training_->folder, command, error_)) asked_ = command;
}

void TrainPanel::Numbers() {
    const auto& s = training_->status;
    PropertyValue("Time", TimeText(s.active_seconds));
    PropertyValue("Episodes", GroupedNumber(static_cast<int64_t>(s.episodes)));
    PropertyValue("Average Score", s.episodes ? Decimal(s.recent_score, "%.1f") : "-");
    PropertyValue("Reached the Goal", s.episodes ? Decimal(100 * s.recent_goals, "%.0f %%") : "-");
    if (s.has_best) PropertyValue("Best Saved Score", Decimal(s.best_score, "%.1f"), tokens::Success);
    PropertyValue("Times Learned", GroupedNumber(static_cast<int64_t>(s.updates)));
    if (!s.checkpoint.empty()) PropertyValue("Last Checkpoint", s.checkpoint);
}

void TrainPanel::Running() {
    const auto& s = training_->status;
    const StateLook look = LookOf(s.state);
    CardBox("##training", "Training", [&] {
        Numbers();
        PropertyValue("Instances", std::to_string(training_->options.robots));
        if (s.state == TrainingState::Running) PropertyValue("Speed", Decimal(s.times_real_time, "%.0fx real time"));
        Gap(tokens::SpaceSm);
        if (!s.warning.empty()) Notice(NoticeTone::Warning, s.warning);
        Text(TextVariant::Label, TextTone::Secondary, "Score and goals are of the last 100 episodes. The training goes on when you close Boron.");
        Gap(tokens::SpaceSm);
        const bool stopping = asked_ == TrainingCommand::Stop, paused = s.state == TrainingState::Paused;
        ControlRow("##training_actions", {
            [&] {
                if (paused) {
                    if (Button("Resume", {.variant = ButtonVariant::Primary, .disabled = asked_.has_value()})) Send(TrainingCommand::Run);
                } else if (Button(asked_ == TrainingCommand::Pause ? "Pausing..." : "Pause", {.disabled = asked_.has_value() || s.state == TrainingState::Starting})) {
                    Send(TrainingCommand::Pause);
                }
            },
            [&] {
                if (Button(stopping ? "Saving..." : "Stop", {.variant = ButtonVariant::Danger, .disabled = stopping, .tooltip = "Saves a checkpoint, so you can go on later"})) {
                    Send(TrainingCommand::Stop);
                }
            }});
    }, [&] { Chip(look.text, look.tone); });
}

void TrainPanel::Last() {
    const auto& s = training_->status;
    const StateLook look = LookOf(s.state);
    CardBox("##last", "Last Training", [&] {
        if (s.state == TrainingState::Failed) Notice(NoticeTone::Error, s.error);
        if (s.state == TrainingState::Interrupted) Notice(NoticeTone::Warning, "It ended without being stopped, for example because the computer was switched off.");
        Numbers();
        if (!training_->options.run.empty()) PropertyValue("Saved In", "checkpoints/" + std::filesystem::path(training_->options.run).filename().string());
    }, [&] { Chip(look.text, look.tone); });
}

void TrainPanel::Render(Editor& ed, AppConfigManager& config, DevicePanel& device) {
    config.UpdatePython();
    const bool was_active = training_ && training_->Active();
    if (Clock::now() >= next_refresh_) Refresh(ed);
    const bool active = training_ && training_->Active();
    if (was_active != active) device.CheckAgain();

    if (active) {
        Running();
    } else {
        const auto notes = device.Check(ed);
        const bool blocked = !notes.empty() && notes.front().level == core::CheckLevel::Error;
        auto& python = config.Python();
        const bool ready = python.Active() != nullptr;
        CardBox("##start", "Start Training", [&] {
            PropertyValue("Instances", std::to_string(ed.project.sim.parallel_instances));
            PropertyValue("Python", python.Finding() && !ready ? "Looking for it..." : python.Summary(), ready ? tokens::TextPrimary : tokens::Warning);
            Gap(tokens::SpaceSm);
            ShowNotes(notes, "Ready to train on this computer.");
            Gap(tokens::SpaceSm);
            const bool can_go_on = training_ && go_on_problem_.empty();
            const auto start = [&] {
                if (Button(can_go_on ? "Start From Scratch" : "Start Training", {.variant = can_go_on ? ButtonVariant::Secondary : ButtonVariant::Primary, .disabled = blocked || !ready,
                           .tooltip = "Begins with a new brain. Earlier checkpoints are kept"})) Start(ed, config, false);
            };
            const auto go_on = [&] {
                if (Button("Go On", {.variant = ButtonVariant::Primary, .disabled = blocked || !ready, .tooltip = "Continues the last training from its newest checkpoint"})) Start(ed, config, true);
            };
            if (can_go_on) ControlRow("##start_actions", {go_on, start});
            else start();
            if (training_ && !can_go_on && !training_->options.run.empty()) {
                Gap(tokens::SpaceSm);
                Text(TextVariant::Label, TextTone::Secondary, go_on_problem_);
            }
        });
        Gap(tokens::SpaceMd);
        if (!ready && !python.Finding()) {
            CardBox("##train_python", "Python for Training", [&] { python_.Render(config, nullptr); });
            Gap(tokens::SpaceMd);
        }
        if (training_) Last();
    }
    if (!error_.empty()) {
        Gap(tokens::SpaceMd);
        Notice(NoticeTone::Error, error_);
    }
}

}  // namespace boron::studio
