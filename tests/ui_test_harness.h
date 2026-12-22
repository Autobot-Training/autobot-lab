#pragma once

#include "studio/ui/theme.h"
#include "studio/ui/typography.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace autobot::tests {

// Deterministic CPU-only Dear ImGui test harness (requires zero GPU, window server, or OS fonts).
// Automatically asserts zero style-color, style-var, font, or ID stack leaks after every frame.
class HeadlessUiHarness {
public:
    explicit HeadlessUiHarness(ImVec2 viewport_size = ImVec2(1280.0f, 800.0f)) {
        prev_ctx_ = ImGui::GetCurrentContext();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);

        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.DisplaySize = viewport_size;
        io.DeltaTime = 1.0f / 60.0f;

        studio::ui::SetChromeConfig(studio::ui::ChromeConfig{
            .ue4_bevel_enabled = true,
            .button_font_weight = 600,
        });
        studio::ui::ApplySlateTheme();
        studio::ui::ConfigureTypography(1.0f);

        // Rasterize font atlas in CPU memory so headless frames run without any GPU backend
        unsigned char* pixels = nullptr;
        int tex_w = 0;
        int tex_h = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &tex_w, &tex_h);
        io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    }

    ~HeadlessUiHarness() {
        if (ctx_) {
            ImGui::DestroyContext(ctx_);
        }
        ImGui::SetCurrentContext(prev_ctx_);
    }

    HeadlessUiHarness(const HeadlessUiHarness&) = delete;
    HeadlessUiHarness& operator=(const HeadlessUiHarness&) = delete;

    template <typename Fn>
    void RunFrame(Fn&& render_fn) {
        ImGui::SetCurrentContext(ctx_);
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        constexpr ImGuiWindowFlags kFlags =
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings;

        REQUIRE(ImGui::Begin("##UnitTestCanvas", nullptr, kFlags));

        const int colors_before = ctx_->ColorStack.Size;
        const int vars_before   = ctx_->StyleVarStack.Size;
        const int fonts_before  = ctx_->FontStack.Size;
        ImGuiWindow* win        = ImGui::GetCurrentWindow();
        const int ids_before    = win->IDStack.Size;

        render_fn();

        CHECK_MESSAGE(ctx_->ColorStack.Size == colors_before, "Leaked ImGui::PushStyleColor!");
        CHECK_MESSAGE(ctx_->StyleVarStack.Size == vars_before, "Leaked ImGui::PushStyleVar!");
        CHECK_MESSAGE(ctx_->FontStack.Size == fonts_before, "Leaked ImGui::PushFont!");
        CHECK_MESSAGE(win->IDStack.Size == ids_before, "Leaked ImGui::PushID!");

        ImGui::End();
        ImGui::Render();
    }

    // Runs a frame for root-level panels (e.g. WelcomePanel) that manage their own top-level ImGui::Begin/End
    template <typename Fn>
    void RunRootFrame(Fn&& render_fn) {
        ImGui::SetCurrentContext(ctx_);
        ImGui::NewFrame();

        const int colors_before = ctx_->ColorStack.Size;
        const int vars_before   = ctx_->StyleVarStack.Size;
        const int fonts_before  = ctx_->FontStack.Size;

        render_fn();

        CHECK_MESSAGE(ctx_->ColorStack.Size == colors_before, "Leaked ImGui::PushStyleColor!");
        CHECK_MESSAGE(ctx_->StyleVarStack.Size == vars_before, "Leaked ImGui::PushStyleVar!");
        CHECK_MESSAGE(ctx_->FontStack.Size == fonts_before, "Leaked ImGui::PushFont!");

        ImGui::Render();
    }

    template <typename Fn>
    void ClickAtRoot(ImVec2 pos, Fn&& render_fn) {
        ImGuiIO& io = ImGui::GetIO();

        io.AddMousePosEvent(pos.x, pos.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunRootFrame(render_fn);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunRootFrame(render_fn);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunRootFrame(render_fn);
    }

    // Simulates hovering, pressing, and releasing the primary mouse button at `pos` across 3 frames
    template <typename Fn>
    void ClickAt(ImVec2 pos, Fn&& render_fn) {
        ImGuiIO& io = ImGui::GetIO();

        // Frame 1: Move mouse over target
        io.AddMousePosEvent(pos.x, pos.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunFrame(render_fn);

        // Frame 2: Press left button
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunFrame(render_fn);

        // Frame 3: Release left button (fires ImGui click)
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunFrame(render_fn);
    }

    // Simulates pressing at `from` and dragging to `to`
    template <typename Fn>
    void DragMouse(ImVec2 from, ImVec2 to, Fn&& render_fn) {
        ImGuiIO& io = ImGui::GetIO();

        io.AddMousePosEvent(from.x, from.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunFrame(render_fn);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunFrame(render_fn);

        io.AddMousePosEvent(to.x, to.y);
        RunFrame(render_fn);

        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunFrame(render_fn);
    }

    int TotalRenderedVertices() const noexcept {
        const ImDrawData* dd = ImGui::GetDrawData();
        return dd ? dd->TotalVtxCount : 0;
    }

    int TotalDrawLists() const noexcept {
        const ImDrawData* dd = ImGui::GetDrawData();
        return dd ? dd->CmdListsCount : 0;
    }

private:
    ImGuiContext* ctx_ = nullptr;
    ImGuiContext* prev_ctx_ = nullptr;
};

}  // namespace autobot::tests
