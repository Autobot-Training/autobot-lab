// boron_trainer <training folder>: trains one project in the background. The studio starts it.
#include "core/training.h"

#include <csignal>
#include <cstdio>
#include <exception>

namespace {

void OnSignal(int) { boron::core::InterruptTraining(); }

int Run(const std::filesystem::path& folder) {
    std::signal(SIGTERM, OnSignal);
    std::signal(SIGINT, OnSignal);
    try {
        return boron::core::RunTraining(folder);
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        return 1;
    }
}

int Usage() {
    std::fprintf(stderr, "usage: boron_trainer <training folder>\n");
    return 2;
}

}  // namespace

#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) { return argc == 2 ? Run(argv[1]) : Usage(); }
#else
int main(int argc, char** argv) { return argc == 2 ? Run(argv[1]) : Usage(); }
#endif
