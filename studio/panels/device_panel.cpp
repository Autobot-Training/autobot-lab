#include "studio/panels/device_panel.h"

#include "core/disk_check.h"
#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/scoring.h"
#include "core/text.h"
#include "core/torch_code.h"
#include "core/training.h"
#include "studio/editor.h"
#include "studio/ui/components.h"

#include <algorithm>
#include <cstdio>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;

void ShowNotes(std::span<const core::CheckNote> notes, std::string_view all_good) {
    if (notes.empty()) Notice(NoticeTone::Ok, all_good);
    for (const auto& note : notes) {
        Notice(note.level == core::CheckLevel::Error ? NoticeTone::Error : note.level == core::CheckLevel::Warning ? NoticeTone::Warning : NoticeTone::Ok, note.text);
    }
}

void DevicePanel::Refresh(const Editor& ed) {
    if (Clock::now() >= next_refresh_) {
        next_refresh_ = Clock::now() + std::chrono::seconds(3);
        device_ = core::ReadDevice(trainings_);
        // The checkpoints go into the project, which may be on another disk.
        if (const uint64_t free = core::FreeDisk(ed.project.project_dir); free && (!device_.disk_free || free < device_.disk_free)) device_.disk_free = free;
        if (crash_revision_ != ed.Revision()) {
            crash_revision_ = ed.Revision();
            early_crash_ = core::CrashWithoutDriving(ed.project);
            network_problem_.clear();
            const auto net = core::WriteTorchCode(ed.project, network_problem_);
            has_dropout_ = net && net->code.find("nn.Dropout(") != std::string::npos;
        }
        already_training_ = false;
        other_trainings_ = 0;
        const auto own = core::TrainingFolder(trainings_, ed.project.project_dir);
        for (const auto& t : core::FindTrainings(trainings_)) {
            if (!t.Active()) continue;
            if (t.folder == own) already_training_ = true;
            else ++other_trainings_;
        }
    }
    if (tester_.Result() && scene_revision_ != ed.Revision()) {
        scene_revision_ = ed.Revision();
        scene_ = core::SceneFingerprint(ed.project);
    }
}

std::vector<core::CheckNote> DevicePanel::Check(const Editor& ed) {
    Refresh(ed);
    core::TrainingPlan plan;
    plan.robots = ed.project.sim.parallel_instances;
    plan.has_engines = !core::NetworkEngines(ed.project).empty();
    plan.has_goal = ed.project.rewards.alive > 0 || std::any_of(ed.project.triggers.begin(), ed.project.triggers.end(), [&](const auto& t) { return t.kind == core::TriggerKind::GoalZone && !core::IsHidden(ed.project, t.id); });
    plan.early_crash = early_crash_;
    plan.network_problem = network_problem_;
    plan.has_dropout = has_dropout_;
    plan.algorithm = ed.project.trainer.algo;
    plan.already_training = already_training_;
    plan.other_trainings = other_trainings_;
    plan.device = device_;
    if (const auto* speed = tester_.Result(); speed && speed->scene == scene_) {
        plan.speed = speed;
        plan.memory_per_robot = speed->memory_per_robot;
    }
    return core::CheckTraining(plan);
}

std::vector<std::pair<std::string, std::string>> DevicePanel::Rows(const Editor& ed) {
    Refresh(ed);
    const std::string cores = std::to_string(device_.cores), threads = std::to_string(device_.threads);
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back(Word("setting.processor"), device_.cores && cores != threads ? Say("device.cores_threads", {{"cores", cores}, {"threads", threads}}) : Say("device.cores", {{"cores", threads}}));
    if (device_.memory) rows.emplace_back(Word("setting.memory_free"), Say("common.of", {{"now", core::MemoryText(device_.memory_free)}, {"all", core::MemoryText(device_.memory)}}));
    if (device_.disk_free) rows.emplace_back(Word("setting.disk_free"), core::DiskText(device_.disk_free));
    if (const auto* speed = tester_.Result(); speed && speed->scene == scene_) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.0f", speed->At(ed.project.sim.parallel_instances));
        rows.emplace_back(Word("setting.physics_speed"), Say("common.real_time", {{"times", text}}));
        rows.emplace_back(Word("setting.best_instances"), std::to_string(speed->BestRobots()));
    }
    return rows;
}

void DevicePanel::Render(Editor& ed) {
    const auto notes = Check(ed);
    const auto rows = Rows(ed);
    CardBox("##device", Word("card.computer"), [&] {
        for (const auto& [label, value] : rows) PropertyValue(label, value);
        auto& robots = ed.project.sim.parallel_instances;
        const auto* speed = tester_.Result();
        const bool current = speed && speed->scene == scene_;
        ControlRow("##speed", {
            [&] { if (Button(tester_.Running() ? Word("device.testing") : Word("device.test"), {.size = ButtonSize::Sm, .disabled = tester_.Running()})) tester_.Start(ed.project, robots); },
            [&] {
                if (tester_.Running()) {
                    if (Button(Word("common.cancel"), {.size = ButtonSize::Sm})) tester_.Cancel();
                } else if (current && robots != speed->BestRobots()) {
                    if (Button(Word("device.use_best"), {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) {
                        robots = speed->BestRobots();
                        ed.Changed();
                    }
                }
            }});
        if (!tester_.Error().empty()) Notice(NoticeTone::Error, tester_.Error());
        if (speed && !current) Text(TextVariant::Label, TextTone::Secondary, Word("device.outdated"));
        ShowNotes(notes, Word("device.ready"));
    });
}

}  // namespace boron::studio
