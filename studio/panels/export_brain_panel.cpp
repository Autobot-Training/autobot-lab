#include "studio/panels/export_brain_panel.h"

#include "core/disk_check.h"
#include "core/training_check.h"
#include "core/graph.h"
#include "core/text.h"
#include "studio/file_dialogs.h"
#include "studio/ui/components.h"

#include <algorithm>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;
using Onnx = core::BrainExport::Onnx;

void ExportBrainPanel::Open(const Editor& ed) {
    open_ = true;
    show_powers_ = false;
    exporter_.Cancel();
    choice_.Refresh(ed.project, true);
}

void ExportBrainPanel::Start(const Editor& ed, AppConfigManager& config) {
    const core::BrainFile* brain = choice_.Chosen();
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    const auto* python = config.Python().Active();
    if (!brain || !net || !python) return;
    exported_revision_ = ed.Revision();
    exporter_.Start(net->robot, python->path, brain->file, *net);
}

std::string SafePowerText(const core::ProjectData& p) {
    int all = 0, on = 0;
    for (const auto* e : core::NetworkEngines(p)) {
        if (core::GoesToPosition(*e)) continue;  // it stays where it is
        ++all;
        on += e->safe_power != 0;
    }
    if (all == 0) return Word("export_brain.power.servos");
    if (on == 0) return Word(all == 1 ? "export_brain.power.one_off" : "export_brain.power.all_off");
    if (on == all) return Word(all == 1 ? "export_brain.power.one_on" : "export_brain.power.all_on");
    return Say("export_brain.power.some_on", {{"count", on}, {"all", all}});
}

void ExportBrainPanel::SafePowers(Editor& ed, const core::BrainNet& net) {
    ControlRow("##safe", {
        [&] { Text(TextVariant::Label, Say("export_brain.power.if_fails", {{"power", SafePowerText(net.robot)}})); },
        [&] { if (Button(show_powers_ ? Word("common.hide") : Word("export_brain.power.change"), {.size = ButtonSize::Sm})) show_powers_ = !show_powers_; },
    });
    if (!show_powers_) return;
    Gap(tokens::SpaceXs);
    CardBox("##powers", Word("export_brain.power.title"), [&] {
        Paragraph(TextVariant::Label, TextTone::Secondary, Word("export_brain.power.about"));
        Gap(tokens::SpaceXs);
        const auto controlled = core::NetworkEngines(net.robot);
        for (auto& e : ed.project.engines) {
            if (std::none_of(controlled.begin(), controlled.end(), [&](const auto* c) { return c->id == e.id && !core::GoesToPosition(*c); })) continue;
            ImGui::PushID(e.id.c_str());
            const auto [lo, hi] = core::SafePowerLimits(e);
            if (PropertyNumber("##power", e.name, &e.safe_power, {.min = lo, .max = hi, .slider_min = lo, .slider_max = hi, .unit = "%"})) ed.Changed();
            ImGui::PopID();
        }
    });
}

void ExportBrainPanel::Outcome(Editor& ed) {
    if (const std::string error = exporter_.Error(); !error.empty()) {
        Notice(NoticeTone::Error, Say("export_brain.failed", {{"error", error}}));
        return;
    }
    const auto* made = exporter_.Result();
    if (!made) return;
    Notice(NoticeTone::Ok, made->onnx == Onnx::Checked ? Word("export_brain.done") : Word("export_brain.done_torch"));
    Gap(tokens::SpaceXs);
    PropertyValue(Word("field.folder"), "exports/" + made->folder.filename().string());
    PropertyValue("PyTorch", Word("export_brain.checked"), tokens::Success);
    if (made->onnx == Onnx::Checked) PropertyValue("ONNX", Word("export_brain.checked"), tokens::Success);
    else PropertyValue("ONNX", made->onnx == Onnx::Unchecked ? Word("export_brain.not_checked") : Word("export_brain.left_out"), tokens::Warning);
    Gap(tokens::SpaceXs);
    if (made->onnx == Onnx::Unchecked) {
        Paragraph(TextVariant::Label, TextTone::Secondary, Word("export_brain.onnx_unchecked"));
        Gap(tokens::SpaceXs);
    } else if (made->onnx == Onnx::Missing) {
        Paragraph(TextVariant::Label, TextTone::Secondary, Word("export_brain.onnx_differs"));
        Gap(tokens::SpaceXs);
    }
    if (made->disk_free && made->disk_free < core::kGoodDisk) {
        Notice(NoticeTone::Warning, Say("training.check.little_disk", {{"free", core::DiskText(made->disk_free)}}));
        Gap(tokens::SpaceXs);
    }
    if (Button(Word("common.open_folder"), {.size = ButtonSize::Sm})) {
        if (const std::string error = ShowFolder(made->folder); !error.empty()) ed.toast.Show(Say("error.could_not_open_folder", {{"error", error}}), 5.0f);
    }
}

void ExportBrainPanel::Render(Editor& ed, AppConfigManager& config) {
    if (!open_) return;
    choice_.Refresh(ed.project);
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    const bool running = exporter_.Running(), python = config.Python().Active() != nullptr;
    if (!running && exported_revision_ != ed.Revision()) exporter_.Cancel();  // the files no longer match the robot
    ModalCard("##export_brain", Word("export_brain.title"), &open_, 620, [&] {
        if (choice_.All().empty()) {
            Notice(NoticeTone::Warning, Word("common.none_trained"));
            return;
        }
        ImGui::BeginDisabled(running);
        if (choice_.Select("##brain")) exporter_.Cancel();
        Gap(tokens::SpaceXs);
        if (net) SafePowers(ed, *net);
        else if (!choice_.CanConnect()) Notice(NoticeTone::Error, choice_.Problem());
        else if (NoticeButton("##problem", NoticeTone::Error, choice_.Problem(), Say("connect_brain.open_from_error"))) choice_.Connect(ed, config.TrainingsDir(), connect_);
        ImGui::EndDisabled();
        connect_.Render(ed);
        if (connect_.TakeConnected()) {
            choice_.Recheck();  // `net` is of no use any more
            return;
        }
        if (!net) return;
        Gap(tokens::SpaceXs);
        if (!python) {
            pythons_.Render(config, nullptr);
            Gap(tokens::SpaceXs);
        }
        Notice(NoticeTone::Warning, Word("export_brain.careful"));
        Gap(tokens::SpaceXs);
        if (running) Text(TextVariant::Label, TextTone::Secondary, Word("export_brain.running"));
        else Outcome(ed);
    }, [&] {
        if (Button(exporter_.Result() ? Word("export_brain.again") : Word("export_brain.title"), {.variant = ButtonVariant::Primary, .disabled = running || !net || !python})) Start(ed, config);
        ImGui::SameLine(0, tokens::SpaceSm);
        if (Button(running ? Word("common.cancel") : Word("common.close"))) {
            if (running) {
                exporter_.Cancel();
            } else {
                open_ = false;
                ImGui::CloseCurrentPopup();
            }
        }
    });
    if (!open_) exporter_.Cancel();
}

}  // namespace boron::studio
