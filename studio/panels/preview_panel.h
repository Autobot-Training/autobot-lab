#pragma once

#include "studio/editor.h"
#include "studio/preview.h"

#include <functional>

namespace boron::studio {

// Preview Mode's right panel. Fills the current content region. `driver` draws who drives, see BrainPanel.
void RenderPreviewPanel(Editor& ed, PreviewSession& session, const std::function<void()>& driver = nullptr);

}  // namespace boron::studio
