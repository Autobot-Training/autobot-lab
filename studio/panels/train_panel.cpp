#include "studio/panels/train_panel.h"

#include "core/text.h"
#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/training_look.h"
#include "studio/ui/components.h"

#include <algorithm>

namespace boron::studio {

using namespace ui;
using core::TrainingCommand;
using core::TrainingState;

namespace {

// One line for each kind. The robot and the rewards also say what to expect.
void ShowChanges(const std::vector<core::ProjectChange>& changes) {
    using core::ChangeKind;
    for (const ChangeKind kind : {ChangeKind::Robot, ChangeKind::Rewards, ChangeKind::Scene, ChangeKind::Learning}) {
        std::vector<std::string> texts;
        for (const auto& c : changes) if (c.kind == kind) texts.push_back(c.text);
        if (texts.empty()) continue;
        const std::string text = core::Say(kind == ChangeKind::Robot     ? "change.group.robot"
                                           : kind == ChangeKind::Rewards ? "change.group.rewards"
                                           : kind == ChangeKind::Scene   ? "change.group.scene"
                                                                         : "change.group.learning",
                                           {{"changes", core::ListText(texts, 4)}});
        if (kind == ChangeKind::Robot || kind == ChangeKind::Rewards) Notice(NoticeTone::Warning, text);
        else Paragraph(TextVariant::Label, TextTone::Secondary, text);
        Gap(tokens::SpaceSm);
    }
    if (!core::SameRules(changes)) {
        Paragraph(TextVariant::Label, TextTone::Secondary, core::Say("change.new_best_score"));
        Gap(tokens::SpaceXs);
    }
}

}  // namespace

void TrainPanel::Update(const Editor& ed, bool shown) {
    if (Clock::now() >= next_refresh_ || (shown && !was_shown_)) Refresh(ed, shown);
    was_shown_ = shown;
}

void TrainPanel::Refresh(const Editor& ed, bool shown) {
    next_refresh_ = Clock::now() + std::chrono::milliseconds(500);
    training_ = core::ReadTraining(core::TrainingFolder(trainings_, ed.project.project_dir));
    const bool active = training_ && training_->Active();
    if (active) ended_unseen_ = false;
    else if (going_on_) ended_unseen_ = training_ && training_->status.state != TrainingState::Stopped;
    going_on_ = active;
    if (!active) asked_.reset();
    if (training_ && !active && shown) {
        std::string why;
        if (!trained_ || trained_started_ != training_->status.started || trained_->project_dir != training_->options.project_dir) trained_ = core::TrainedProject(*training_, why);
        trained_started_ = training_->status.started;
        if (trained_) go_on_ = core::CheckGoOn(*training_, *trained_, ed.project);
        else go_on_ = {.problem = why};
    } else if (active && asked_ && HasDone(*asked_, training_->status.state)) {
        asked_.reset();
    }
    progress_.Update(training_ && !training_->options.run.empty() ? std::filesystem::path(training_->options.run) / "progress.csv" : "");
    can_watch_ = training_ && (training_->Active() || core::HasRecordings(training_->folder));
}

bool TrainPanel::Start(const Editor& ed, AppConfigManager& config, TrainStart how) {
    error_.clear();
    if (how == TrainStart::AsBefore && (!training_ || !trained_)) {
        error_ = core::Say("training.nothing_to_go_on");
        return false;
    }
    const auto* python = config.Python().Active();
    if (!python) {
        error_ = "Training needs a Python with PyTorch.";
        return false;
    }
    const core::TrainingOptions options{.project_name = ed.project.name, .project_dir = ed.project.project_dir, .python = python->path.string(),
                                        .robots = how == TrainStart::AsBefore ? training_->options.robots : ed.project.sim.parallel_instances,
                                        .low_priority = ed.project.sim.ui_friendly_priority, .go_on = how != TrainStart::Scratch};
    const bool started = core::StartTraining(trainings_, trainer_.empty() ? ProgramFile("boron_trainer") : trainer_, how == TrainStart::AsBefore ? *trained_ : ed.project, options, error_);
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
    TrainingNumbers(s);
    PropertyValue("Times Learned", GroupedNumber(static_cast<int64_t>(s.updates)));
    if (!s.checkpoint.empty()) PropertyValue("Last Checkpoint", s.checkpoint);
}

void TrainPanel::StartButtons(const Editor& ed, AppConfigManager& config, bool blocked, bool ready) {
    const auto button = [&](const char* label, TrainStart how, ButtonVariant variant, const char* tooltip, float width = 0) {
        // The checks are about the open project, not about the one it trained with.
        const bool disabled = !ready || (blocked && how != TrainStart::AsBefore);
        if (Button(label, {.variant = variant, .disabled = disabled, .width = width, .tooltip = tooltip})) Start(ed, config, how);
    };
    const char* const scratch = "Begins with a new brain and the project as it is now. Earlier checkpoints are kept";
    if (!training_ || !go_on_.as_before) {
        button("Start Training", TrainStart::Scratch, ButtonVariant::Primary, scratch);
        if (training_ && !training_->options.run.empty()) {
            Gap(tokens::SpaceSm);
            Paragraph(TextVariant::Label, TextTone::Secondary, go_on_.problem);
        }
        return;
    }
    if (go_on_.problem.empty() && go_on_.changes.empty()) {
        ControlRow("##start_actions", {
            [&] { button("Go On", TrainStart::GoOn, ButtonVariant::Primary, "Continues the last training from its newest checkpoint"); },
            [&] { button("Start From Scratch", TrainStart::Scratch, ButtonVariant::Secondary, scratch); },
        });
        return;
    }

    if (!go_on_.problem.empty()) {
        Notice(NoticeTone::Warning, go_on_.problem);
    } else {
        Text(TextVariant::CardTitle, TextTone::Secondary, "Changed Since the Last Training");
        Gap(tokens::SpaceXs);
        ShowChanges(go_on_.changes);
    }
    Gap(tokens::SpaceSm);
    const float width = ImGui::GetContentRegionAvail().x;
    const bool fits = go_on_.problem.empty();
    if (fits) button("Go On With Changes", TrainStart::GoOn, ButtonVariant::Primary, "Keeps what the brain has learned and continues with the project as it is now", width);
    button("Go On As Before", TrainStart::AsBefore, fits ? ButtonVariant::Secondary : ButtonVariant::Primary,
           "Keeps what the brain has learned and continues with the project it trained with. Your changes stay in the open project", width);
    button("Start From Scratch", TrainStart::Scratch, ButtonVariant::Secondary, scratch, width);
}

void TrainPanel::Running() {
    const auto& s = training_->status;
    const StateLook look = LookOf(s.state);
    CardBox("##training", "Training", [&] {
        Numbers();
        PropertyValue("Instances", std::to_string(training_->options.robots));
        SpeedRow(s);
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

constexpr size_t kMost = 240;  // values of a curve, about one for each pixel of the panel

void TrainPanel::ScoreCurve(float height) {
    const std::vector<float> curve = progress_.Curve(&core::ProgressPoint::score, kMost);
    LinePlot("##curve", curve, {.lowest = 0, .highest = 0, .capacity = curve.size(), .height = height});
}

float TrainPanel::IndicatorWidth() const { return HasIndicator() ? ChipSize(TrainingLabel(training_->status.state)).x : 0; }

bool TrainPanel::Indicator(const BarArea& bar, float right) {
    if (!HasIndicator()) return false;
    const auto& s = training_->status;
    const std::string label = TrainingLabel(s.state);
    const ImVec2 size = ChipSize(label);
    ImGui::SetCursorScreenPos(ImVec2(std::floor(right - size.x), bar.CenterY(size.y)));
    const bool clicked = Chip(label, s.state == TrainingState::TimeUp ? ChipTone::Green : LookOf(s.state).tone, true);
    HoverCard("##training_card", right, tokens::InspectorWidth, [&] {
        TrainingNumbers(s);
        SpeedRow(s);
        if (progress_.Points().size() >= 2) {
            Gap(tokens::SpaceSm);
            Text(TextVariant::Label, TextTone::Secondary, "Average Score From the Start");
            ScoreCurve(56);
        }
        if (!s.warning.empty()) Notice(NoticeTone::Warning, s.warning);
        if (s.state == TrainingState::Failed) Notice(NoticeTone::Error, s.error);
        if (training_->Active()) {
            Gap(tokens::SpaceMd);
            if (const auto command = TrainingButtons(s.state, asked_, ButtonSize::Sm)) Send(*command);
        }
    });
    return clicked;
}

void TrainPanel::Curves() {
    if (progress_.Points().size() < 2) return;
    const auto plot = [&](const char* id, const char* title, float core::ProgressPoint::* value, LinePlotProps props, float scale = 1) {
        std::vector<float> curve = progress_.Curve(value, kMost);
        for (float& v : curve) v *= scale;
        props.capacity = curve.size();
        CardBox(id, title, [&] { LinePlot("##curve", curve, props); });
    };
    using P = core::ProgressPoint;
    CardBox("##score_curve", "Average Score", [&] { ScoreCurve(tokens::PlotHeight); });
    plot("##goal_curve", "Reached the Goal", &P::goals, {.lowest = 0, .highest = 100, .unit = "%", .color = tokens::AccentHover}, 100);
    plot("##try_curve", "Trying Things Out", &P::exploration, {.lowest = 0, .highest = 0, .color = tokens::Warning});
    plot("##loss_curve", "Value Loss", &P::value_loss, {.lowest = 0, .highest = 0, .color = tokens::NodeActPin});
    Gap(tokens::SpaceSm);
    Paragraph(TextVariant::Label, TextTone::Secondary, "From the start until now, " + GroupedNumber(static_cast<int64_t>(training_->status.episodes)) + " episodes.");
}

void TrainPanel::Render(Editor& ed, AppConfigManager& config, DevicePanel& device) {
    config.UpdatePython();
    ended_unseen_ = false;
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
            StartButtons(ed, config, blocked, ready);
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
