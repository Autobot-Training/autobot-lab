#include "studio/panels/python_panel.h"

#include "core/scene_ops.h"
#include "core/training_check.h"
#include "studio/ui/components.h"

#include <algorithm>

namespace boron::studio {

using namespace ui;

void PythonPanel::Add(AppConfigManager& config, const std::string& path) {
    error_.clear();
    // Looked at right away, because a wrong place should not end up in the settings. Takes a moment only.
    const auto info = core::LookAtPython(core::TrimName(path));
    if (!info) {
        error_ = "There is no working Python at " + path;
        return;
    }
    config.AddPython(info->path.string(), info->Ready());
    path_[0] = '\0';
    if (!info->Ready()) error_ = "Added Python " + info->version + ", but it cannot train: " + info->problem;
}

void PythonPanel::OwnCopy(AppConfigManager& config, bool present) {
    auto& python = config.Python();
    if (!present) {
        const std::string problem = core::OwnPythonProblem();
        const bool busy = python.SettingUp();
        if (ChoiceRow("##own", {.title = "Boron's Own Copy", .value = "PyTorch included", .detail = "Kept apart from every other Python on this computer",
                                .chip = busy ? "Setting Up" : problem.empty() ? "Not Set Up" : "Not Supported", .tone = busy ? ChipTone::Blue : ChipTone::Neutral,
                                .disabled = busy || !problem.empty(), .tooltip = problem.empty() ? nullptr : problem.c_str()})) asking_ = true;
        if (const auto* progress = python.Progress()) {
            asking_ = false;
            const auto stage = progress->stage.load();
            const std::string what = stage == core::SetupStage::Python ? "Downloading Python" : stage == core::SetupStage::Packages ? "Downloading and installing PyTorch" : "Trying it out";
            Gap(tokens::SpaceSm);
            ControlRow("##own_progress", {
                [&] { Text(TextVariant::Label, TextTone::Secondary, what + "... " + core::DiskText(progress->bytes) + " so far"); },
                [&] { if (Button("Cancel##own", {.size = ButtonSize::Sm})) python.CancelSetUp(); }});
        } else if (asking_) {
            Gap(tokens::SpaceSm);
            Notice(NoticeTone::Warning, std::string("Boron downloads Python ") + core::kOwnPythonVersion + " and PyTorch " + core::kOwnTorchVersion + ", " + core::kOwnPythonDownload +
                       ", from github.com and the Python package index. They take " + core::kOwnPythonDisk + " in Boron's own folder and change nothing else on this computer.");
            Gap(tokens::SpaceSm);
            ControlRow("##own_ask", {
                [&] {
                    if (Button("Download", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) {
                        asking_ = false;
                        python.SetUpOwn();
                    }
                },
                [&] { if (Button("Cancel##own", {.size = ButtonSize::Sm})) asking_ = false; }});
        }
    }
    if (!python.OwnError().empty()) {
        Gap(tokens::SpaceSm);
        Notice(NoticeTone::Error, python.OwnError());
    }
}

void PythonPanel::Render(AppConfigManager& config, const std::function<void()>& browse) {
    config.UpdatePython();
    auto& python = config.Python();
    const auto& found = python.Found();
    const auto* active = python.Active();
    if (found.empty()) {
        Text(TextVariant::Label, TextTone::Secondary, python.Finding() ? "Looking for Python on this computer..." : "No Python was found on this computer.");
        Gap(tokens::SpaceSm);
    }
    std::string choose;
    bool own_present = false;
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& info = found[i];
        ChoiceRowProps row;
        const bool own = python.IsOwn(info);
        own_present = own_present || own;
        const std::string title = own ? std::string("Boron's Own Copy") : "Python " + info.version;
        const std::string middle = (own ? "Python " + info.version + ", " : "") + (info.torch.empty() ? std::string("No PyTorch") : "PyTorch " + info.torch);
        const std::string where = info.path.string();
        row.title = title;
        row.value = middle;
        row.detail = where;
        row.selected = &info == active;
        row.disabled = !info.Ready();
        const bool best = i == 0 && info.Ready();
        row.chip = !info.torch.empty() && info.Ready() ? (info.untested ? "Not Tested" : best ? "Recommended" : "Ready")
                   : info.torch.empty() && info.problem == "PyTorch is missing" ? "PyTorch Missing" : "Not Supported";
        row.tone = !info.Ready() ? ChipTone::Neutral : info.untested ? ChipTone::Amber : ChipTone::Green;
        row.tooltip = !info.Ready() ? info.problem.c_str() : info.untested ? "Boron was not tried with this version of PyTorch yet. Press Test." : nullptr;
        if (ChoiceRow(("##python" + where).c_str(), row) && !row.selected) choose = where;
    }
    OwnCopy(config, own_present);
    if (!choose.empty()) config.ChoosePython(choose);

    Gap(tokens::SpaceSm);
    if (python.ChoiceLost()) {
        Notice(NoticeTone::Warning, "The Python you chose is gone or can no longer train: " + python.chosen + ". Choose another one.");
        Gap(tokens::SpaceSm);
    } else if (!active && !python.Finding()) {
        Notice(NoticeTone::Warning, "Training needs a Python with PyTorch. Set up Boron's own copy, or install PyTorch into one of these and press Search Again.");
        Gap(tokens::SpaceSm);
    }
    if (active && !python.Testing()) {
        if (const auto* test = python.TestOf(active->path)) {
            Notice(test->error.empty() ? NoticeTone::Ok : NoticeTone::Error,
                   test->error.empty() ? "It works. A small network learned, and was saved and loaded." : "The test failed: " + test->error);
            Gap(tokens::SpaceSm);
        }
    }
    if (!error_.empty()) {
        Notice(NoticeTone::Error, error_);
        Gap(tokens::SpaceSm);
    }
    ControlRow("##python_actions", {
        [&] {
            if (Button(python.Testing() ? "Testing..." : "Test", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm, .disabled = !active || python.Testing(),
                       .tooltip = "Train a small network with the chosen Python"})) python.Test(active->path);
        },
        [&] {
            if (Button(python.Finding() ? "Searching..." : "Search Again", {.size = ButtonSize::Sm, .disabled = python.Finding()})) {
                error_.clear();
                python.Find();
            }
        },
        [&] {
            const bool own = std::any_of(found.begin(), found.end(), [&](const auto& i) { return python.IsOwn(i); });
            if (own) {
                if (Button("Remove Own Copy", {.size = ButtonSize::Sm, .disabled = python.Testing(), .tooltip = "Deletes only the Python that Boron downloaded"})) config.RemoveOwnPython();
            } else if (core::OwnPythonProblem().empty() && Button("Set Up Own Copy...", {.size = ButtonSize::Sm, .disabled = python.SettingUp() || asking_})) {
                asking_ = true;
            }
        },
        [&] { TextField("##python_path", "Another Python or virtual environment", path_.data(), path_.size(), 300); },
        [&] { if (Button("Add", {.size = ButtonSize::Sm, .disabled = path_[0] == '\0'})) Add(config, path_.data()); },
        [&] { if (browse && Button("Browse...##python", {.size = ButtonSize::Sm})) browse(); }});
}

}  // namespace boron::studio
