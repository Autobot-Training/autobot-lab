#pragma once

#include <doctest/doctest.h>
#include <imgui_internal.h>

#include <cstring>

namespace boron::tests {

// Where the first row of the Hierarchy begins on the screen, once it was drawn.
inline float TreeTop() {
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (std::strstr(w->Name, "##tree")) return w->ContentRegionRect.Min.y;
    }
    FAIL("The Hierarchy was not drawn");
    return 0;
}

}  // namespace boron::tests
