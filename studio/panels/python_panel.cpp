#include "studio/panels/python_panel.h"

#include "core/scene_ops.h"
#include "studio/ui/components.h"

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

void PythonPanel::Render(AppConfigManager& config, const std::function<void()>& browse) {
    auto& python = config.Python();
    const auto& found = python.Found();
    const auto* active = python.Active();
    if (found.empty()) {
        Text(TextVariant::Label, TextTone::Secondary, python.Finding() ? "Looking for Python on this computer..." : "No Python was found on this computer.");
        Gap(tokens::SpaceSm);
    }
    std::string choose;
    for (size_t i = 0; i < found.size(); ++i) {
        const auto& info = found[i];
        ChoiceRowProps row;
        const std::string title = "Python " + info.version, middle = info.torch.empty() ? std::string("No PyTorch") : "PyTorch " + info.torch;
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
    ChoiceRow("##own", {.title = "Boron's Own Copy", .value = "PyTorch included", .detail = "Kept apart from every other Python on this computer",
                        .chip = "Coming Soon", .disabled = true, .tooltip = "Arrives with training"});
    if (!choose.empty()) config.ChoosePython(choose);

    Gap(tokens::SpaceSm);
    if (python.ChoiceLost()) {
        Notice(NoticeTone::Warning, "The Python you chose is gone or can no longer train: " + python.chosen + ". Choose another one.");
        Gap(tokens::SpaceSm);
    } else if (!active && !python.Finding()) {
        Notice(NoticeTone::Warning, "Training needs a Python with PyTorch. Install PyTorch into one of these, then press Search Again.");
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
        [&] { TextField("##python_path", "Another Python or virtual environment", path_.data(), path_.size(), 300); },
        [&] { if (Button("Add", {.size = ButtonSize::Sm, .disabled = path_[0] == '\0'})) Add(config, path_.data()); },
        [&] { if (browse && Button("Browse...##python", {.size = ButtonSize::Sm})) browse(); }});
}

}  // namespace boron::studio
