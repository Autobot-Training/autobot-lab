#pragma once

#include "core/brain_export.h"
#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/brain_panel.h"
#include "studio/panels/python_panel.h"

namespace boron::studio {

// What the engines of the network do when a sensor fails, in a few words: "all engines off".
std::string SafePowerText(const core::ProjectData& p);

// "Export Brain": a trained brain as a folder that runs without Boron.
class ExportBrainPanel {
public:
    void Open(const Editor& ed);
    bool IsOpen() const noexcept { return open_; }
    void Render(Editor& ed, AppConfigManager& config);

    BrainChoice& Choice() noexcept { return choice_; }
    void Start(const Editor& ed, AppConfigManager& config);
    void ShowSafePowers(bool show) noexcept { show_powers_ = show; }
    const core::BrainExporter& Exporter() const noexcept { return exporter_; }

private:
    void SafePowers(Editor& ed, const core::BrainNet& net);
    void Outcome(Editor& ed);

    bool open_ = false;
    bool show_powers_ = false;         // the slider of every engine
    BrainChoice choice_;
    ConnectBrainPanel connect_;
    core::BrainExporter exporter_;
    uint64_t exported_revision_ = 0;   // the project may change while it runs or afterwards
    PythonPanel pythons_;              // shown when none is ready
};

}  // namespace boron::studio
