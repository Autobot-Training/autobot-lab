#pragma once

#include "studio/editor.h"

#include <functional>

namespace boron::studio {

struct ExportActions {
    std::function<void()> export_brn;
    std::function<void()> export_mjz;
    std::function<void()> export_brain;
    std::function<void()> import_environment;
    std::function<void()> import_robot;
};

// Frame 6: project folder summary, package export and cross-project reuse.
// `trained` = there is a brain to export.
void RenderExportModal(Editor& ed, bool* open, bool trained, const ExportActions& actions);

}  // namespace boron::studio
