#include "studio/panels/compile_panel.h"

#include "core/device.h"
#include "core/text.h"
#include "core/training_check.h"
#include "studio/ui/components.h"

#include <cmath>
#include <cstdio>

namespace boron::studio {

using namespace ui;

CompilePanel::Job::~Job() {
    cancel = true;
    if (thread.joinable()) thread.join();
}

CompilePanel::~CompilePanel() = default;

void CompilePanel::Open(const core::ProjectData& p) {
    open_ = true;
    job_.reset();
    error_.clear();
    robots_ = p.sim.parallel_instances;
    net_ = core::WriteTorchCode(p, error_);
}

void CompilePanel::Start(const std::filesystem::path& python, const std::filesystem::path& folder) {
    python_ = python;
    // The weights, what they change by, and two numbers per weight that the optimizer keeps.
    const auto needed = static_cast<uint64_t>(net_->weights) * 4 * 4;
    const auto device = core::ReadDevice(folder);
    job_ = std::make_unique<Job>();
    if (device.memory_free && needed > device.memory_free) {
        job_->result.error = core::Say("blueprint.test.memory", {{"needed", core::MemoryText(needed)}, {"free", core::MemoryText(device.memory_free)}});
        job_->done = true;
        return;
    }
    job_->thread = std::thread([&job = *job_, python, folder, net = *net_, robots = robots_] {
        try {
            job.result = core::TestNetwork(python, net, robots, folder, &job.cancel);
        } catch (const std::exception& ex) {
            job.result.error = ex.what();
        }
        job.done = true;
    });
}

void CompilePanel::Render(AppConfigManager& config) {
    if (!open_) return;
    auto& python = config.Python();
    const auto* active = python.Active();
    if (net_ && active && (!job_ || python_ != active->path)) {
        job_.reset();
        Start(active->path, python.Folder());
    }
    const auto* result = Result();
    ModalCard("##compile", "Compile to PyTorch", &open_, 720, [&] {
        if (!net_) {
            Notice(NoticeTone::Error, error_);
            return;
        }
        if (!active) {
            pythons_.Render(config, nullptr);
            Gap(tokens::SpaceMd);
        } else if (!result) {
            Text(TextVariant::Label, TextTone::Secondary, core::Say("blueprint.test.running", {{"version", active->torch}}));
        } else if (result->error.empty()) {
            Notice(NoticeTone::Ok, core::Say("blueprint.test.works", {{"version", result->torch}}));
        } else {
            Notice(NoticeTone::Error, core::Say("blueprint.test.failed", {{"error", result->error}}));
        }
        Gap(tokens::SpaceSm);
        PropertyValue("Inputs", GroupedNumber(net_->inputs));
        PropertyValue("Outputs", GroupedNumber(net_->outputs));
        PropertyValue("Weights", GroupedNumber(net_->weights));
        if (result && result->error.empty()) {
            char ms[32];
            std::snprintf(ms, sizeof(ms), "%.*f ms", result->decision_ms < 1 ? 3 : 1, result->decision_ms);
            PropertyValue("One Decision for " + std::to_string(robots_) + (robots_ == 1 ? " Robot" : " Robots"), ms);
        }
        Gap(tokens::SpaceSm);
        CodeView("##code", net_->code, 300);
    }, [&] {
        if (Button("Copy Code", {.disabled = !net_})) ImGui::SetClipboardText(net_->code.c_str());
        ImGui::SameLine(0, tokens::SpaceSm);
        if (Button("Close", {.variant = ButtonVariant::Primary})) {
            open_ = false;
            ImGui::CloseCurrentPopup();
        }
    });
    if (!open_) job_.reset();  // ends a test that still runs
}

}  // namespace boron::studio
