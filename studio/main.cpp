#include "core/scene_data.h"
#include "studio/app_config.h"
#include "studio/panels/welcome_panel.h"
#include "studio/play.h"
#include "studio/serializer.h"
#include "studio/ui/icons.h"
#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"
#include "studio/ui/typography.h"
#include "studio/workspace.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>

namespace {

constexpr int kLauncherWidth = 1260;
constexpr int kLauncherHeight = 780;
constexpr int kStudioWidth = 1440;
constexpr int kStudioHeight = 880;
constexpr int kCaptureFrames = 30;

SDL_GPUDevice* CreatePreferredGPUDevice() {
    constexpr SDL_GPUShaderFormat kFormats =
        SDL_GPU_SHADERFORMAT_MSL |
        SDL_GPU_SHADERFORMAT_SPIRV |
        SDL_GPU_SHADERFORMAT_DXIL;

#if defined(BORON_PLATFORM_MACOS)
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

void TransitionToStudioWindow(SDL_Window* window, const boron::core::ProjectData& proj, bool hidden) {
    const std::string title = "Boron — " + proj.name + " [" + proj.project_dir + "]";
    SDL_SetWindowTitle(window, title.c_str());
    SDL_SetWindowMinimumSize(
        window,
        boron::studio::ui::tokens::MinStudioWindowWidth,
        boron::studio::ui::tokens::MinStudioWindowHeight);
    SDL_SetWindowSize(window, kStudioWidth, kStudioHeight);
    if (!hidden) {
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

void TransitionToLauncherWindow(SDL_Window* window, std::string_view version, bool hidden) {
    const std::string title = "Boron v" + std::string(version);
    SDL_SetWindowTitle(window, title.c_str());
    SDL_SetWindowMinimumSize(
        window,
        boron::studio::ui::tokens::MinLauncherWindowWidth,
        boron::studio::ui::tokens::MinLauncherWindowHeight);
    if (!hidden) {
        SDL_SetWindowSize(window, kLauncherWidth, kLauncherHeight);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

// Copies a rendered RGBA/BGRA target to a .bmp file (used by --capture).
bool SaveTextureAsBmp(SDL_GPUDevice* dev, SDL_GPUTexture* tex, SDL_GPUTextureFormat fmt, int w, int h, const std::string& path) {
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = static_cast<Uint32>(w * h * 4);
    SDL_GPUTransferBuffer* buf = SDL_CreateGPUTransferBuffer(dev, &info);
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src{};
    src.texture = tex;
    src.w = static_cast<Uint32>(w);
    src.h = static_cast<Uint32>(h);
    src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = buf;
    SDL_DownloadFromGPUTexture(pass, &src, &dst);
    SDL_EndGPUCopyPass(pass);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_WaitForGPUFences(dev, true, &fence, 1);
    SDL_ReleaseGPUFence(dev, fence);

    const SDL_PixelFormat pf = fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ? SDL_PIXELFORMAT_BGRX32 : SDL_PIXELFORMAT_RGBX32;
    bool ok = false;
    if (void* px = SDL_MapGPUTransferBuffer(dev, buf, false)) {
        if (SDL_Surface* surf = SDL_CreateSurfaceFrom(w, h, pf, px, w * 4)) {
            ok = SDL_SaveBMP(surf, path.c_str());
            SDL_DestroySurface(surf);
        }
        SDL_UnmapGPUTransferBuffer(dev, buf);
    }
    SDL_ReleaseGPUTransferBuffer(dev, buf);
    return ok;
}

// Draws the frame once more, into a picture.
void SaveFrame(SDL_GPUDevice* gpu_device, ImDrawData* draw_data, SDL_GPUTextureFormat format, const std::string& path) {
    const int w = static_cast<int>(draw_data->DisplaySize.x * draw_data->FramebufferScale.x);
    const int h = static_cast<int>(draw_data->DisplaySize.y * draw_data->FramebufferScale.y);
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = format;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = static_cast<Uint32>(w);
    ti.height = static_cast<Uint32>(h);
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(gpu_device, &ti);
    SDL_GPUCommandBuffer* cap = SDL_AcquireGPUCommandBuffer(gpu_device);
    Imgui_ImplSDLGPU3_PrepareDrawData(draw_data, cap);
    SDL_GPUColorTargetInfo ct{};
    ct.texture = target;
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cap, &ct, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(draw_data, cap, pass);
    SDL_EndGPURenderPass(pass);
    SDL_SubmitGPUCommandBuffer(cap);
    if (!SaveTextureAsBmp(gpu_device, target, ti.format, w, h, path)) {
        std::cerr << "Capture failed: " << SDL_GetError() << "\n";
    }
    SDL_ReleaseGPUTexture(gpu_device, target);
}

}  // namespace

int main(int argc, char* argv[]) {
    bool smoke_test = false;
    bool play = false;  // --play: does the steps it reads, with a hidden window. See studio/play.h
    std::string cli_project_path;
    std::string capture_path;  // --capture out.bmp: render a few hidden frames, save the last one, exit
    std::string capture_view;  // --view edit|list|settings|help|model|preview|brain|connect|exportbrain|safepower|train|blueprint|export, or a folder such as Content/Sensors

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smoke_test = true;
        } else if (std::strcmp(argv[i], "--play") == 0) {
            play = true;
            smoke_test = true;
        } else if (std::strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
            smoke_test = true;
        } else if (std::strcmp(argv[i], "--view") == 0 && i + 1 < argc) {
            capture_view = argv[++i];
        } else if (argv[i][0] != '-') {
            cli_project_path = argv[i];
        }
    }

    if (play && !std::getenv("BORON_CONFIG_DIR")) {
        std::cerr << "Set BORON_CONFIG_DIR to an empty folder first, so that --play cannot change your own settings.\n";
        return 1;
    }

    const auto info = boron::core::GetBuildInfo();

    SDL_SetAppMetadata("Boron", std::string(info.version).c_str(), "boron");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    const std::string initial_title = "Boron v" + std::string(info.version);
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
#if defined(BORON_PLATFORM_LINUX)
    if (auto pixels = boron::studio::ui::AppIconPixels(256); SDL_Surface* icon = SDL_CreateSurfaceFrom(256, 256, SDL_PIXELFORMAT_RGBA32, pixels.data(), 256 * 4)) {
        SDL_SetWindowIcon(window, icon);
        SDL_DestroySurface(icon);
    }
#endif
    SDL_SetWindowMinimumSize(
        window,
        boron::studio::ui::tokens::MinLauncherWindowWidth,
        boron::studio::ui::tokens::MinLauncherWindowHeight);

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
    (void)boron::studio::ui::ConfigureTypography(pixel_density);
    boron::studio::ui::ApplySlateTheme();

    ImGui_ImplSDL3_InitForSDLGPU(window);
    ImGui_ImplSDLGPU3_InitInfo imgui_gpu_info{};
    imgui_gpu_info.Device = gpu_device;
    imgui_gpu_info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_device, window);
    imgui_gpu_info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&imgui_gpu_info);

    boron::studio::AppConfigManager app_config;
    const bool first_play = play && !std::filesystem::exists(app_config.ConfigFilePath());
    app_config.Load();
    if (first_play) app_config.SetDefaultProjectsDir((app_config.ConfigFilePath().parent_path() / "projects").string());  // not among the user's own
    app_config.Python().Find();
    if (!capture_path.empty()) app_config.Python().Wait();

    boron::studio::WelcomePanel welcome_panel(app_config, info);

    std::optional<boron::studio::StudioWorkspace> workspace;
    const auto open_workspace = [&](boron::core::ProjectData project) {
        TransitionToStudioWindow(window, project, smoke_test);
        workspace.emplace(std::move(project), app_config, info, gpu_device);
        if (welcome_panel.TakeImported()) workspace->GreetImported();
    };
    const auto close_workspace = [&] {
        workspace->RememberView();
        // Refresh the hub's summary, but only with what is actually on disk.
        if (const auto& ed = workspace->State(); !ed.Dirty()) {
            const auto& p = ed.project;
            app_config.TouchRecentProject(p.name, p.project_dir, p.RigSummaryLabel(), p.template_id, p.sim.parallel_instances,
                                          false, p.trainer.algo);
        }
        workspace.reset();
        app_config.RefreshDiskStatus();
        welcome_panel.ClearBannerMessage();
        TransitionToLauncherWindow(window, info.version, smoke_test);
    };

    // Optional CLI direct-open support
    if (!cli_project_path.empty()) {
        boron::core::ProjectData loaded;
        std::string err;
        if (boron::studio::LoadProjectFromDisk(cli_project_path, loaded, err)) {
            app_config.TouchRecentProject(
                loaded.name,
                loaded.project_dir,
                loaded.RigSummaryLabel(),
                loaded.template_id,
                loaded.sim.parallel_instances);
            open_workspace(std::move(loaded));
        } else {
            std::cerr << "Warning: Could not open CLI project path '" << cli_project_path << "': " << err << "\n";
        }
    }

    if (!workspace && capture_view == "settings") welcome_panel.ShowSettings();
    if (!workspace && capture_view == "templates") welcome_panel.ShowTemplates();
    if (workspace && !capture_view.empty()) {
        using boron::studio::WorkspaceView;
        using boron::studio::ui::StudioMode;
        auto& state = workspace->State();
        if (capture_view == "preview") {
            state.mode = StudioMode::Preview;
            if (!state.project.sensors.empty()) state.selected = state.project.sensors.front().id;
        }
        if (capture_view == "air") {  // a wing with its forces
            state.mode = StudioMode::Preview;
            const auto& parts = state.project.parts;
            const auto wing = std::find_if(parts.begin(), parts.end(), [](const auto& part) { return part.aero.enabled; });
            if (wing != parts.end()) state.selected = wing->id;
        }
        if (capture_view == "train") state.mode = StudioMode::Train;
        if (capture_view == "brain") {
            state.mode = StudioMode::Preview;
            workspace->Brain().LetBrainDrive(true);
        }
        if (capture_view == "connect") {
            state.mode = StudioMode::Preview;
            workspace->Brain().LetBrainDrive(true);
            workspace->Brain().Choice().Refresh(state.project);
            workspace->Brain().Choice().Connect(state, app_config.TrainingsDir(), workspace->Brain().Connections());
        }
        if (capture_view == "blueprint") {
            state.view = WorkspaceView::Blueprint;
            state.graph_focus = !state.project.blueprint.nodes.empty();
            if (state.graph_focus) state.graph_nodes = {state.project.blueprint.nodes.front().id};
        }
        if (capture_view == "edit" && !state.project.parts.empty()) state.selected = state.project.parts.back().id;
        if (capture_view == "engine" || capture_view == "sensor") {  // placing one
            const auto& p = state.project;
            const auto hinge = std::find_if(p.engines.begin(), p.engines.end(), [](const auto& e) { return e.kind != boron::core::EngineKind::Thruster; });
            if (capture_view == "sensor" && !p.sensors.empty()) state.selected = p.sensors.front().id;
            else if (hinge != p.engines.end()) state.selected = hinge->id;
            state.focus_view = true;
            if (capture_view == "engine") state.Try(hinge != p.engines.end() ? 0.7f * hinge->range_max : 0);
        }
        if (capture_view == "thruster" && !state.project.engines.empty()) {
            for (const auto& e : state.project.engines) if (e.kind == boron::core::EngineKind::Thruster) state.selected = e.id;
            state.focus_view = true;
        }
        if (capture_view == "several") {  // a selection of more than one
            std::vector<std::string> ids;
            for (size_t i = 0; i < std::min<size_t>(3, state.project.parts.size()); ++i) ids.push_back(state.project.parts[state.project.parts.size() - 1 - i].id);
            for (const auto& engine : state.project.engines) if (ids.size() < 5) ids.push_back(engine.id);
            if (!ids.empty()) state.SelectSeveral(ids, ids.front());
        }
        if (capture_view == "search") state.search = "wing";
        if (const auto models = boron::studio::ListModels(state.project.project_dir); capture_view == "model" && !models.empty()) {
            state.pending_model = models.front();
        }
        if (capture_view == "compile") workspace->Compile().Open(state.project);
        if (capture_view == "settings") {
            workspace->ShowSettings();
            workspace->Device().Tester().Start(state.project, state.project.sim.parallel_instances);
        }
        if (capture_view == "help") {
            workspace->ShowSettings();
            workspace->Help().Open("Gamma");
        }
        if (capture_view == "list") workspace->Browser().list_view = true;
        if (capture_view.starts_with("Content")) workspace->Browser().Open(capture_view);
        if (capture_view == "export") workspace->OpenExportModal();
        if (capture_view == "safepower") {
            workspace->ExportBrain().Open(state);
            workspace->ExportBrain().ShowSafePowers(true);
        }
        if (capture_view == "exportbrain") {
            workspace->ExportBrain().Open(state);
            workspace->ExportBrain().Start(state, app_config);
        }
        if (capture_view == "about") workspace->OpenAbout();
    }

    // Automated smoke-test hook exercising Welcome Hub -> Create Project -> Studio -> Close Project -> Welcome Hub
    const char* smoke_proj_env = std::getenv("BORON_SMOKE_PROJECT_DIR");

    std::cout << "Boron v" << info.version << " (" << info.platform << ")\n"
              << "GPU Backend: " << gpu_driver << " | Dear ImGui " << IMGUI_VERSION << " (docking)\n"
              << "Logical CPU Cores: " << info.logical_cpu_cores
              << " | Recommended Instances: " << info.recommended_instances << "\n"
              << "Config File: " << app_config.ConfigFilePath().string() << "\n";

    const auto drop_file = [&](const std::filesystem::path& file) {
        if (workspace) {
            workspace->ImportModel(file);
        } else {
            std::optional<boron::core::ProjectData> opened;
            if (welcome_panel.ImportPackage(file.string(), opened) && opened) open_workspace(std::move(*opened));
        }
    };
    boron::studio::Player player;
    player.on_drop = drop_file;
    if (play) player.ReadStandardInput();

    bool running = true;
    int rendered_frames = 0;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
                drop_file(event.drop.data);
            }
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                 event.window.windowID == SDL_GetWindowID(window))) {
                if (workspace) {
                    workspace->RequestExit(boron::studio::StudioWorkspace::Exit::Quit);
                } else {
                    running = false;
                }
            }
        }

        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            if (workspace) workspace->KeepCopy();
            SDL_Delay(16);
            continue;
        }

        // Smoke-test lifecycle transitions across frames
        if (smoke_test && smoke_proj_env && smoke_proj_env[0] != '\0') {
            if (rendered_frames == 1 && !workspace) {
                boron::core::ProjectData created;
                std::string err;
                if (!boron::studio::CreateNewProjectOnDisk(
                        smoke_proj_env,
                        "Smoke_RC_Plane",
                        boron::core::ProjectTemplateKind::StarterRcPlane,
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
                open_workspace(std::move(created));
            } else if (rendered_frames == 3 && workspace) {
                close_workspace();
            }
        }

        if (play && !player.BeforeFrame()) break;

        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        if (!workspace) {
            if (auto chosen = welcome_panel.Render(window, gpu_driver)) {
                open_workspace(std::move(*chosen));
                if (welcome_panel.TakeWatchRequest()) workspace->State().mode = boron::studio::ui::StudioMode::Train;
            }
        } else {
            workspace->Render(window, gpu_driver);
            while (capture_view == "compile" && workspace->Compile().Running()) SDL_Delay(20);
            while (capture_view == "exportbrain" && workspace->ExportBrain().Exporter().Running()) SDL_Delay(20);
            while (capture_view == "settings" && workspace->Device().Tester().Running()) SDL_Delay(20);
            if (capture_view == "train" && rendered_frames == 0) {  // wait for recordings, then show a moment of them
                auto& watch = workspace->Watch().Session();
                const auto ready = [&] {
                    for (size_t i = 0; i < watch.Views(); ++i) if (!watch.At(i).episode) return false;
                    return true;
                };
                for (int i = 0; i < 100 && workspace->Train().CanWatch() && !ready(); ++i, SDL_Delay(50)) watch.Advance(0);
                for (int i = 0; i < 30; ++i) watch.Advance(0.1);
            }
            if (capture_view == "brain" && rendered_frames == 0) {  // tested, and on its way
                workspace->Brain().StartTest(workspace->State(), app_config);
                while (workspace->Brain().Test().Running()) SDL_Delay(20);
                auto& preview = workspace->Preview();
                for (int i = 0; i < 200 && preview.BrainDrives() && !preview.BrainReady(); ++i, SDL_Delay(50)) preview.Advance(0);
                for (int i = 0; i < 15; ++i) preview.Advance(0.1);
            }
            if (capture_view == "air" && rendered_frames == 0) {
                auto& preview = workspace->Preview();
                for (size_t i = 0; preview.Sim() && i < workspace->State().project.engines.size(); ++i) {
                    preview.Sim()->SetCommand(i, workspace->State().project.engines[i].kind == boron::core::EngineKind::Thruster ? 40.0f : 0.0f);
                }
                for (int i = 0; i < 6; ++i) preview.Advance(0.1);
            }
            if (capture_view == "preview" && rendered_frames == 0) {  // show it a moment after the start
                auto& preview = workspace->Preview();
                for (size_t i = 0; preview.Sim() && i < workspace->State().project.engines.size(); ++i) preview.Sim()->SetCommand(i, 20);
                for (int i = 0; i < 20; ++i) preview.Advance(0.1);
            }
        }

        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();

        SDL_GPUCommandBuffer* cmd_buf = SDL_AcquireGPUCommandBuffer(gpu_device);
        if (!cmd_buf) {
            std::cerr << "SDL_AcquireGPUCommandBuffer failed: " << SDL_GetError() << "\n";
            break;
        }

        if (workspace) {
            workspace->RenderGpu(cmd_buf);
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
        const int target_frames = !capture_path.empty() ? kCaptureFrames
            : (smoke_proj_env && smoke_proj_env[0] != '\0') ? 5 : 3;
        if (!capture_path.empty() && rendered_frames == kCaptureFrames) {
            SaveFrame(gpu_device, draw_data, imgui_gpu_info.ColorTargetFormat, capture_path);
        }
        if (const auto shot = player.TakeShot()) SaveFrame(gpu_device, draw_data, imgui_gpu_info.ColorTargetFormat, *shot);
        if (smoke_test && !play && rendered_frames >= target_frames) {
            running = false;
        }

        // Only once the frame is submitted: its draw data points at the workspace's 3D texture.
        if (workspace) {
            using Exit = boron::studio::StudioWorkspace::Exit;
            if (workspace->ExitRequested() == Exit::Quit) {
                running = false;
            } else if (workspace->ExitRequested() == Exit::ToHub) {
                close_workspace();
            }
        }
    }

    if (workspace && capture_path.empty()) workspace->RememberView();
    workspace.reset();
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
