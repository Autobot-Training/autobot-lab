#include "core/scene_data.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <cstring>
#include <iostream>
#include <string>

namespace {

SDL_GPUDevice* CreatePreferredGPUDevice() {
    constexpr SDL_GPUShaderFormat kFormats =
        SDL_GPU_SHADERFORMAT_MSL |
        SDL_GPU_SHADERFORMAT_SPIRV |
        SDL_GPU_SHADERFORMAT_DXIL;

#if defined(AUTOBOT_PLATFORM_MACOS)
    // First-class Metal backend on macOS
    if (SDL_GPUDevice* dev = SDL_CreateGPUDevice(kFormats, false, "metal")) {
        return dev;
    }
#else
    // Prefer Vulkan on Linux and Windows, with automatic fallback (e.g., D3D12 on older Windows drivers)
    if (SDL_GPUDevice* dev = SDL_CreateGPUDevice(kFormats, false, "vulkan")) {
        return dev;
    }
#endif
    return SDL_CreateGPUDevice(kFormats, false, nullptr);
}

}  // namespace

int main(int argc, char* argv[]) {
    bool smoke_test = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-test") == 0) {
            smoke_test = true;
        }
    }

    const auto info = autobot::core::GetBuildInfo();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    const std::string title = "Autobot Lab v" + std::string(info.version);
    constexpr int kLauncherWidth = 960;
    constexpr int kLauncherHeight = 620;

    SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (smoke_test) {
        window_flags |= SDL_WINDOW_HIDDEN;
    }

    SDL_Window* window = SDL_CreateWindow(title.c_str(), kLauncherWidth, kLauncherHeight, window_flags);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }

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

    const char* gpu_driver = SDL_GetGPUDeviceDriver(gpu_device);
    std::cout << "Autobot Lab v" << info.version << " (" << info.platform << ")\n"
              << "GPU Backend: " << (gpu_driver ? gpu_driver : "unknown") << "\n"
              << "Logical CPU Cores: " << info.logical_cpu_cores
              << " | Recommended Instances: " << info.recommended_instances << "\n";

    bool running = true;
    int rendered_frames = 0;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                       event.window.windowID == SDL_GetWindowID(window)) {
                running = false;
            }
        }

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
            // UE4 dark slate clear color (#181A1F)
            SDL_GPUColorTargetInfo color_target{};
            color_target.texture = swapchain_tex;
            color_target.clear_color = SDL_FColor{0.094f, 0.102f, 0.122f, 1.0f};
            color_target.load_op = SDL_GPU_LOADOP_CLEAR;
            color_target.store_op = SDL_GPU_STOREOP_STORE;

            SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(cmd_buf, &color_target, 1, nullptr);
            SDL_EndGPURenderPass(render_pass);
        }

        SDL_SubmitGPUCommandBuffer(cmd_buf);

        ++rendered_frames;
        if (smoke_test && rendered_frames >= 3) {
            running = false;
        }
    }

    SDL_WaitForGPUIdle(gpu_device);
    SDL_ReleaseWindowFromGPUDevice(gpu_device, window);
    SDL_DestroyGPUDevice(gpu_device);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
