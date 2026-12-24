#pragma once

#include "studio/editor.h"
#include "studio/preview.h"

namespace boron::studio {

// Preview Mode's right panel. Fills the current content region.
void RenderPreviewPanel(Editor& ed, PreviewSession& session);

}  // namespace boron::studio
