#include "studio/panels/export_brain_panel.h"

#include "core/graph.h"
#include "core/text.h"
#include "studio/file_dialogs.h"
#include "studio/ui/components.h"

#include <algorithm>

namespace boron::studio {

using namespace ui;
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
        ++all;
        on += e->safe_power != 0;
    }
    if (on == 0) return all == 1 ? "the engine is off" : "all engines off";
    if (on == all) return all == 1 ? "the engine keeps running" : "all engines keep running";
    return std::to_string(on) + " of " + std::to_string(all) + (on == 1 ? " engines keeps running" : " engines keep running");
}

void ExportBrainPanel::SafePowers(Editor& ed, const core::BrainNet& net) {
    ControlRow("##safe", {
        [&] { Text(TextVariant::Label, "If a sensor fails: " + SafePowerText(net.robot)); },
        [&] { if (Button(show_powers_ ? "Hide" : "Change", {.size = ButtonSize::Sm})) show_powers_ = !show_powers_; },
    });
    if (!show_powers_) return;
    Gap(tokens::SpaceXs);
    CardBox("##powers", "Safe Power", [&] {
        Paragraph(TextVariant::Label, TextTone::Secondary, "What each engine does when a sensor fails. Zero is not always safe: a drone would fall.");
        Gap(tokens::SpaceXs);
        const auto controlled = core::NetworkEngines(net.robot);
        for (auto& e : ed.project.engines) {
            if (std::none_of(controlled.begin(), controlled.end(), [&](const auto* c) { return c->id == e.id; })) continue;
            ImGui::PushID(e.id.c_str());
            if (PropertyNumber("##power", e.name, &e.safe_power, {.min = -100, .max = 100, .slider_min = -100, .slider_max = 100, .unit = "%"})) ed.Changed();
            ImGui::PopID();
        }
    });
}

void ExportBrainPanel::Outcome(Editor& ed) {
    if (const std::string error = exporter_.Error(); !error.empty()) {
        Notice(NoticeTone::Error, "The export did not work: " + error);
        return;
    }
    const auto* made = exporter_.Result();
    if (!made) return;
    Notice(NoticeTone::Ok, made->onnx == Onnx::Checked ? "Exported. The files decide like the original brain." : "Exported. The PyTorch files decide like the original brain.");
    Gap(tokens::SpaceXs);
    PropertyValue("Folder", "exports/" + made->folder.filename().string());
    PropertyValue("PyTorch", "Checked", tokens::Success);
    if (made->onnx == Onnx::Checked) PropertyValue("ONNX", "Checked", tokens::Success);
    else PropertyValue("ONNX", made->onnx == Onnx::Unchecked ? "Not checked" : "Left out", tokens::Warning);
    Gap(tokens::SpaceXs);
    if (made->onnx == Onnx::Unchecked) {
        Paragraph(TextVariant::Label, TextTone::Secondary, "This Python cannot run ONNX files. To check it: python run_brain.py onnx, in a Python with onnxruntime.");
        Gap(tokens::SpaceXs);
    } else if (made->onnx == Onnx::Missing) {
        Paragraph(TextVariant::Label, TextTone::Secondary, "The ONNX file did not decide like the original.");
        Gap(tokens::SpaceXs);
    }
    if (Button("Open Folder", {.size = ButtonSize::Sm})) {
        if (const std::string error = ShowFolder(made->folder); !error.empty()) ed.toast.Show("Could not open folder: " + error, 5.0f);
    }
}

void ExportBrainPanel::Render(Editor& ed, AppConfigManager& config) {
    if (!open_) return;
    choice_.Refresh(ed.project);
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    const bool running = exporter_.Running(), python = config.Python().Active() != nullptr;
    if (!running && exported_revision_ != ed.Revision()) exporter_.Cancel();  // the files no longer match the robot
    ModalCard("##export_brain", "Export Brain", &open_, 620, [&] {
        if (choice_.All().empty()) {
            Notice(NoticeTone::Warning, "There is no trained brain yet. Train the robot first.");
            return;
        }
        ImGui::BeginDisabled(running);
        if (choice_.Select("##brain")) exporter_.Cancel();
        Gap(tokens::SpaceXs);
        if (net) SafePowers(ed, *net);
        else if (!choice_.CanConnect()) Notice(NoticeTone::Error, choice_.Problem());
        else if (NoticeButton("##problem", NoticeTone::Error, choice_.Problem(), core::Say("connect_brain.open_from_error"))) choice_.Connect(ed, config.TrainingsDir(), connect_);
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
        Notice(NoticeTone::Warning, "On a real robot, test with low power and an emergency stop first. The brain has only driven a simulation.");
        Gap(tokens::SpaceXs);
        if (running) Text(TextVariant::Label, TextTone::Secondary, "Writing the files and comparing them with the original...");
        else Outcome(ed);
    }, [&] {
        if (Button(exporter_.Result() ? "Export Again" : "Export Brain", {.variant = ButtonVariant::Primary, .disabled = running || !net || !python})) Start(ed, config);
        ImGui::SameLine(0, tokens::SpaceSm);
        if (Button(running ? "Cancel" : "Close")) {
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
