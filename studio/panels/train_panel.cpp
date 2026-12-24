#include "studio/panels/train_panel.h"

#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/training_look.h"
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

}  // namespace

void TrainPanel::Update(const Editor& ed) {
    if (Clock::now() >= next_refresh_) Refresh(ed);
}

void TrainPanel::Refresh(const Editor& ed) {
    next_refresh_ = Clock::now() + std::chrono::milliseconds(500);
    training_ = core::ReadTraining(core::TrainingFolder(trainings_, ed.project.project_dir));
    if (training_ && !training_->Active()) {
        asked_.reset();
        go_on_problem_ = core::GoOnProblem(trainings_, ed.project, ed.project.project_dir);
    } else if (training_ && asked_ && HasDone(*asked_, training_->status.state)) {
        asked_.reset();
    }
    progress_.Update(training_ && !training_->options.run.empty() ? std::filesystem::path(training_->options.run) / "progress.csv" : "");
    can_watch_ = training_ && (training_->Active() || core::HasRecordings(training_->folder));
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
    PropertyValue("Average Score", s.episodes ? ScoreText(s.recent_score) : "-");
    PropertyValue("Reached the Goal", s.episodes ? GoalsText(s.recent_goals) : "-");
    if (s.has_best) PropertyValue("Best Saved Score", ScoreText(s.best_score), tokens::Success);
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
        Paragraph(TextVariant::Label, TextTone::Secondary, "Score and goals are of the last 100 episodes. The training goes on when you close Boron.");
        Gap(tokens::SpaceSm);
        if (const auto clicked = TrainingButtons(s.state, asked_)) Send(*clicked);
    }, [&] { Chip(look.text, look.tone); });
}

void TrainPanel::Last() {
    const auto& s = training_->status;
    const StateLook look = LookOf(s.state);
    CardBox("##last", "Last Training", [&] {
        if (s.state == TrainingState::Failed) Notice(NoticeTone::Error, s.error);
        if (s.state == TrainingState::Interrupted) Notice(NoticeTone::Warning, "It ended without being stopped, for example because the computer was switched off.");
        Numbers();
        if (!training_->options.run.empty()) PropertyValue("Folder", std::filesystem::path(training_->options.run).filename().string());
    }, [&] { Chip(look.text, look.tone); });
}

void TrainPanel::Curves() {
    if (progress_.Points().size() < 2) return;
    constexpr size_t kMost = 240;  // about one value for each pixel of the panel
    const auto plot = [&](const char* id, const char* title, float core::ProgressPoint::* value, LinePlotProps props, float scale = 1) {
        std::vector<float> curve = progress_.Curve(value, kMost);
        for (float& v : curve) v *= scale;
        props.capacity = curve.size();
        CardBox(id, title, [&] { LinePlot("##curve", curve, props); });
    };
    using P = core::ProgressPoint;
    plot("##score_curve", "Average Score", &P::score, {.lowest = 0, .highest = 0});
    plot("##goal_curve", "Reached the Goal", &P::goals, {.lowest = 0, .highest = 100, .unit = "%", .color = tokens::AccentHover}, 100);
    plot("##try_curve", "Trying Things Out", &P::exploration, {.lowest = 0, .highest = 0, .color = tokens::Warning});
    plot("##loss_curve", "Value Loss", &P::value_loss, {.lowest = 0, .highest = 0, .color = tokens::NodeActPin});
    Gap(tokens::SpaceSm);
    Paragraph(TextVariant::Label, TextTone::Secondary, "From the start until now, " + GroupedNumber(static_cast<int64_t>(progress_.Points().back().episodes)) + " episodes.");
}

void TrainPanel::Render(Editor& ed, AppConfigManager& config, DevicePanel& device) {
    config.UpdatePython();
    const bool active = training_ && training_->Active();
    if (was_active_ != active) device.CheckAgain();
    was_active_ = active;

    if (active) {
        Running();
        Curves();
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
                Paragraph(TextVariant::Label, TextTone::Secondary, go_on_problem_);
            }
        });
        Gap(tokens::SpaceMd);
        if (!ready && !python.Finding()) {
            CardBox("##train_python", "Python for Training", [&] { python_.Render(config, nullptr); });
            Gap(tokens::SpaceMd);
        }
        if (training_) {
            Last();
            Curves();
        }
    }
    if (!error_.empty()) {
        Gap(tokens::SpaceMd);
        Notice(NoticeTone::Error, error_);
    }
}

}  // namespace boron::studio
