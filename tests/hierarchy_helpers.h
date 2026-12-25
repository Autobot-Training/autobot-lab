#pragma once

#include <doctest/doctest.h>
#include <imgui_internal.h>

#include <cstring>

namespace boron::tests {

// Where the rows of the Hierarchy are on the screen, once it was drawn.
inline ImRect TreeArea() {
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (std::strstr(w->Name, "##tree")) return w->WorkRect;
    }
    FAIL("The Hierarchy was not drawn");
    return {};
}
inline float TreeTop() {
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (std::strstr(w->Name, "##tree")) return w->ContentRegionRect.Min.y;
    }
    FAIL("The Hierarchy was not drawn");
    return 0;
}

}  // namespace boron::tests
