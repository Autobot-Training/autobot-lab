#include "core/scene_data.h"

#include <iostream>

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    const auto info = autobot::core::GetBuildInfo();
    std::cout << "Autobot Lab v" << info.version << " (" << info.platform << ")\n"
              << "Detected logical CPU cores: " << info.logical_cpu_cores
              << " | Recommended parallel instances: " << info.recommended_instances << "\n";
    return 0;
}
