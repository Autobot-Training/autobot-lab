#pragma once

#include "core/brain_export.h"
#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/brain_panel.h"
#include "studio/panels/python_panel.h"

namespace boron::studio {

// "Export Brain": a trained brain as a folder that runs without Boron.
class ExportBrainPanel {
public:
    void Open(const Editor& ed);
    bool IsOpen() const noexcept { return open_; }
    void Render(Editor& ed, AppConfigManager& config);

    BrainChoice& Choice() noexcept { return choice_; }
    void Start(const Editor& ed, AppConfigManager& config);
    const core::BrainExporter& Exporter() const noexcept { return exporter_; }

private:
    void SafePowers(Editor& ed);
    void Outcome(Editor& ed);

    bool open_ = false;
    BrainChoice choice_;
    core::BrainExporter exporter_;
    uint64_t exported_revision_ = 0;   // the project may change while it runs or afterwards
    PythonPanel pythons_;              // shown when none is ready
};

}  // namespace boron::studio
