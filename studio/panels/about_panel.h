#pragma once

#include "core/scene_data.h"

namespace boron::studio {

// The logo, the version, the license and what Boron is built with.
void RenderAbout(bool* open, const core::BuildInfo& info);

}  // namespace boron::studio
