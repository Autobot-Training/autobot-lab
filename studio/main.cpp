#include "core/scene_data.h"
#include "studio/app_config.h"
#include "studio/panels/welcome_panel.h"
#include "studio/serializer.h"
#include "studio/theme.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>

namespace {

enum class AppMode : uint8_t {
    Launcher = 0,
    Studio = 1,
};

constexpr int kLauncherWidth = 1260;
constexpr int kLauncherHeight = 780;
constexpr int kStudioWidth = 1440;
constexpr int kStudioHeight = 880;

SDL_GPUDevice* CreatePreferredGPUDevice() {
    constexpr SDL_GPUShaderFormat kFormats =
        SDL_GPU_SHADERFORMAT_MSL |
        SDL_GPU_SHADERFORMAT_SPIRV |
        SDL_GPU_SHADERFORMAT_DXIL;

#if defined(AUTOBOT_PLATFORM_MACOS)
    if (SDL_GPUDevice* dev = SDL_CreateGPUDevice(kFormats, false, "metal")) {
        return dev;
    }
#else
    if (SDL_GPUDevice* dev = SDL_CreateGPUDevice(kFormats, false, "vulkan")) {
        return dev;
    }
#endif
    return SDL_CreateGPUDevice(kFormats, false, nullptr);
}

void TransitionToStudioWindow(SDL_Window* window, const autobot::core::ProjectData& proj, bool hidden) {
    const std::string title = "Autobot Lab — " + proj.name + " [" + proj.project_dir + "]";
    SDL_SetWindowTitle(window, title.c_str());
    SDL_SetWindowMinimumSize(
        window,
        autobot::studio::ui::tokens::MinStudioWindowWidth,
        autobot::studio::ui::tokens::MinStudioWindowHeight);
    if (!hidden) {
        SDL_SetWindowSize(window, kStudioWidth, kStudioHeight);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

void TransitionToLauncherWindow(SDL_Window* window, std::string_view version, bool hidden) {
    const std::string title = "Autobot Lab v" + std::string(version);
    SDL_SetWindowTitle(window, title.c_str());
    SDL_SetWindowMinimumSize(
        window,
        autobot::studio::ui::tokens::MinLauncherWindowWidth,
        autobot::studio::ui::tokens::MinLauncherWindowHeight);
    if (!hidden) {
        SDL_SetWindowSize(window, kLauncherWidth, kLauncherHeight);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    bool smoke_test = false;
    std::string cli_project_path;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smoke_test = true;
        } else if (argv[i][0] != '-') {
            cli_project_path = argv[i];
        }
    }

    const auto info = autobot::core::GetBuildInfo();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    const std::string initial_title = "Autobot Lab v" + std::string(info.version);
    SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (smoke_test) {
        window_flags |= SDL_WINDOW_HIDDEN;
    }

    SDL_Window* window = SDL_CreateWindow(initial_title.c_str(), kLauncherWidth, kLauncherHeight, window_flags);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(
        window,
        autobot::studio::ui::tokens::MinLauncherWindowWidth,
        autobot::studio::ui::tokens::MinLauncherWindowHeight);

    SDL_GPUDevice* gpu_device = CreatePreferredGPUDevice();
    if (!gpu_device) {
        std::cerr << "SDL_CreateGPUDevice failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    if (!SDL_ClaimWindowForGPUDevice(gpu_device, window)) {
        std::cerr << "SDL_ClaimWindowForGPUDevice failed: " << SDL_GetError() << "\n";
        SDL_DestroyGPUDevice(gpu_device);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    SDL_SetGPUSwapchainParameters(
        gpu_device,
        window,
        SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
        SDL_GPU_PRESENTMODE_VSYNC);

    const char* raw_driver = SDL_GetGPUDeviceDriver(gpu_device);
    const std::string gpu_driver = raw_driver ? raw_driver : "unknown";

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;

    const float pixel_density = SDL_GetWindowPixelDensity(window);
    (void)autobot::studio::ConfigureStudioFonts(pixel_density);
    autobot::studio::ApplyStudioTheme();

    ImGui_ImplSDL3_InitForSDLGPU(window);
    ImGui_ImplSDLGPU3_InitInfo imgui_gpu_info{};
    imgui_gpu_info.Device = gpu_device;
    imgui_gpu_info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_device, window);
    imgui_gpu_info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&imgui_gpu_info);

    autobot::studio::AppConfigManager app_config;
    app_config.Load();
    app_config.ProbePythonEnvironment();

    autobot::studio::WelcomePanel welcome_panel(app_config, info);

    AppMode app_mode = AppMode::Launcher;
    std::optional<autobot::core::ProjectData> active_project;

    // Optional CLI direct-open support
    if (!cli_project_path.empty()) {
        autobot::core::ProjectData loaded;
        std::string err;
        if (autobot::studio::LoadProjectFromDisk(cli_project_path, loaded, err)) {
            app_config.TouchRecentProject(
                loaded.name,
                loaded.project_dir,
                loaded.RigSummaryLabel(),
                loaded.template_id,
                loaded.sim.parallel_instances);
            active_project = std::move(loaded);
            app_mode = AppMode::Studio;
            TransitionToStudioWindow(window, *active_project, smoke_test);
        } else {
            std::cerr << "Warning: Could not open CLI project path '" << cli_project_path << "': " << err << "\n";
        }
    }

    // Automated smoke-test hook exercising Welcome Hub -> Create Project -> Studio -> Close Project -> Welcome Hub
    const char* smoke_proj_env = std::getenv("AUTOBOT_SMOKE_PROJECT_DIR");

    std::cout << "Autobot Lab v" << info.version << " (" << info.platform << ")\n"
              << "GPU Backend: " << gpu_driver << " | Dear ImGui " << IMGUI_VERSION << " (docking)\n"
              << "Logical CPU Cores: " << info.logical_cpu_cores
              << " | Recommended Instances: " << info.recommended_instances << "\n"
              << "Config File: " << app_config.ConfigFilePath().string() << "\n"
              << app_config.PythonStatus().SummaryLabel() << "\n";

    bool running = true;
    int rendered_frames = 0;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                       event.window.windowID == SDL_GetWindowID(window)) {
                running = false;
            }
        }

        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(16);
            continue;
        }

        // Smoke-test lifecycle transitions across frames
        if (smoke_test && smoke_proj_env && smoke_proj_env[0] != '\0') {
            if (rendered_frames == 1 && app_mode == AppMode::Launcher) {
                autobot::core::ProjectData created;
                std::string err;
                if (!autobot::studio::CreateNewProjectOnDisk(
                        smoke_proj_env,
                        "Smoke_RC_Plane",
                        autobot::core::ProjectTemplateKind::StarterRcPlane,
                        info.recommended_instances,
                        created,
                        err)) {
                    std::cerr << "Smoke-test project creation failed: " << err << "\n";
                    return 2;
                }
                app_config.TouchRecentProject(
                    created.name,
                    created.project_dir,
                    created.RigSummaryLabel(),
                    created.template_id,
                    created.sim.parallel_instances);
                active_project = std::move(created);
                app_mode = AppMode::Studio;
                TransitionToStudioWindow(window, *active_project, smoke_test);
            } else if (rendered_frames == 3 && app_mode == AppMode::Studio) {
                active_project.reset();
                app_mode = AppMode::Launcher;
                app_config.RefreshDiskStatus();
                TransitionToLauncherWindow(window, info.version, smoke_test);
            }
        }

        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        if (app_mode == AppMode::Launcher) {
            if (auto chosen = welcome_panel.Render(window, gpu_driver)) {
                active_project = std::move(*chosen);
                app_mode = AppMode::Studio;
                TransitionToStudioWindow(window, *active_project, smoke_test);
            }
        } else if (active_project.has_value()) {
            bool request_close_project = false;

            if (ImGui::BeginMainMenuBar()) {
                if (ImGui::BeginMenu("File")) {
                    if (ImGui::MenuItem("Save Project", "Cmd+S")) {
                        std::string err;
                        autobot::studio::SaveProjectToDisk(*active_project, err);
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Close Project (Welcome Hub)")) {
                        request_close_project = true;
                    }
                    ImGui::EndMenu();
                }

                ImGui::Separator();
                ImGui::TextColored(autobot::studio::ThemeTokens::AccentBlue, "%s", active_project->name.c_str());
                ImGui::TextDisabled(" (%s)", active_project->RigSummaryLabel().c_str());

                const std::string status_text =
                    std::to_string(active_project->sim.physics_hz) + "/" +
                    std::to_string(active_project->sim.brain_hz) + " Hz  |  " +
                    std::to_string(active_project->sim.parallel_instances) + " Inst  |  " +
                    "GPU: " + gpu_driver + "  |  " +
                    std::to_string(static_cast<int>(io.Framerate + 0.5f)) + " FPS";
                const float text_w = ImGui::CalcTextSize(status_text.c_str()).x;
                const float avail_w = ImGui::GetContentRegionAvail().x;
                if (avail_w > text_w + 12.0f) {
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail_w - text_w - 8.0f);
                }
                ImGui::TextColored(autobot::studio::ThemeTokens::AccentGreen, "%s", status_text.c_str());
                ImGui::EndMainMenuBar();
            }

            ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());

            if (request_close_project) {
                active_project.reset();
                app_mode = AppMode::Launcher;
                app_config.RefreshDiskStatus();
                welcome_panel.ClearBannerMessage();
                TransitionToLauncherWindow(window, info.version, smoke_test);
            }
        }

        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();

        SDL_GPUCommandBuffer* cmd_buf = SDL_AcquireGPUCommandBuffer(gpu_device);
        if (!cmd_buf) {
            std::cerr << "SDL_AcquireGPUCommandBuffer failed: " << SDL_GetError() << "\n";
            break;
        }

        SDL_GPUTexture* swapchain_tex = nullptr;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd_buf, window, &swapchain_tex, nullptr, nullptr)) {
            std::cerr << "SDL_WaitAndAcquireGPUSwapchainTexture failed: " << SDL_GetError() << "\n";
            SDL_CancelGPUCommandBuffer(cmd_buf);
            break;
        }

        if (swapchain_tex != nullptr) {
            Imgui_ImplSDLGPU3_PrepareDrawData(draw_data, cmd_buf);

            SDL_GPUColorTargetInfo color_target{};
            color_target.texture = swapchain_tex;
            color_target.clear_color = SDL_FColor{0.082f, 0.090f, 0.106f, 1.0f};
            color_target.load_op = SDL_GPU_LOADOP_CLEAR;
            color_target.store_op = SDL_GPU_STOREOP_STORE;

            SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(cmd_buf, &color_target, 1, nullptr);
            ImGui_ImplSDLGPU3_RenderDrawData(draw_data, cmd_buf, render_pass);
            SDL_EndGPURenderPass(render_pass);
        }

        SDL_SubmitGPUCommandBuffer(cmd_buf);

        ++rendered_frames;
        const int target_frames = (smoke_proj_env && smoke_proj_env[0] != '\0') ? 5 : 3;
        if (smoke_test && rendered_frames >= target_frames) {
            running = false;
        }
    }

    SDL_WaitForGPUIdle(gpu_device);
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();

    SDL_ReleaseWindowFromGPUDevice(gpu_device, window);
    SDL_DestroyGPUDevice(gpu_device);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
