#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>

// Tests never read or change the settings of whoever runs them.
int main(int argc, char** argv) {
    const auto dir = std::filesystem::temp_directory_path() / ("boron_test_config_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
    const bool own = !std::getenv("BORON_CONFIG_DIR");
#if defined(_WIN32)
    if (own) _putenv_s("BORON_CONFIG_DIR", dir.string().c_str());
#else
    if (own) setenv("BORON_CONFIG_DIR", dir.c_str(), 1);
#endif
    const int result = doctest::Context(argc, argv).run();
    std::error_code ec;
    if (own) std::filesystem::remove_all(dir, ec);
    return result;
}
