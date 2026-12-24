#include "studio/panels/device_panel.h"

#include "core/graph.h"
#include "core/scoring.h"
#include "core/training.h"
#include "studio/editor.h"
#include "studio/ui/components.h"

#include <algorithm>
#include <cstdio>

namespace boron::studio {

using namespace ui;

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
        if (crash_revision_ != ed.Revision()) {
            crash_revision_ = ed.Revision();
            early_crash_ = core::CrashWithoutDriving(ed.project);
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
    plan.has_goal = ed.project.rewards.alive > 0 || std::any_of(ed.project.triggers.begin(), ed.project.triggers.end(), [](const auto& t) { return t.kind == core::TriggerKind::GoalZone; });
    plan.early_crash = early_crash_;
    plan.already_training = already_training_;
    plan.other_trainings = other_trainings_;
    plan.device = device_;
    if (const auto* speed = tester_.Result(); speed && speed->scene == scene_) {
        plan.speed = speed;
        plan.memory_per_robot = speed->memory_per_robot;
    }
    return core::CheckTraining(plan);
}

void DevicePanel::Render(Editor& ed) {
    const auto notes = Check(ed);
    CardBox("##device", "This Computer", [&] {
        const auto [cores, threads] = std::pair(device_.cores, device_.threads);
        PropertyValue("Processor", cores && cores != threads ? std::to_string(cores) + " cores, " + std::to_string(threads) + " threads"
                                                             : std::to_string(threads) + " cores");
        if (device_.memory) PropertyValue("Memory Free", core::MemoryText(device_.memory_free) + " of " + core::MemoryText(device_.memory));
        if (device_.disk_free) PropertyValue("Disk Free", core::DiskText(device_.disk_free));

        auto& robots = ed.project.sim.parallel_instances;
        const auto* speed = tester_.Result();
        const bool current = speed && speed->scene == scene_;
        if (current) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.0fx real time", speed->At(robots));
            PropertyValue("Physics Speed", text);
            PropertyValue("Best Instances", std::to_string(speed->BestRobots()));
        }
        ControlRow("##speed", {
            [&] { if (Button(tester_.Running() ? "Testing..." : "Test Speed", {.size = ButtonSize::Sm, .disabled = tester_.Running()})) tester_.Start(ed.project, robots); },
            [&] {
                if (tester_.Running()) {
                    if (Button("Cancel", {.size = ButtonSize::Sm})) tester_.Cancel();
                } else if (current && robots != speed->BestRobots()) {
                    if (Button("Use Best", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) {
                        robots = speed->BestRobots();
                        ed.Changed();
                    }
                }
            }});
        if (!tester_.Error().empty()) Notice(NoticeTone::Error, tester_.Error());
        if (speed && !current) Text(TextVariant::Label, TextTone::Secondary, "The scene changed. Test again.");
        ShowNotes(notes, "Ready to train on this computer.");
    });
}

}  // namespace boron::studio
