#pragma once

#include "studio/app_config.h"

#include <array>
#include <functional>
#include <string>

namespace boron::studio {

// The list of Pythons to choose from, with tests and a way to add one. Used wherever PyTorch is needed.
class PythonPanel {
public:
    // `browse` opens the system's file dialog; its answer goes to Add().
    void Render(AppConfigManager& config, const std::function<void()>& browse);
    void Add(AppConfigManager& config, const std::string& path);

private:
    std::array<char, 512> path_{};
    std::string error_;
    bool asking_ = false;   // whether to download Boron's own copy
    void OwnCopy(AppConfigManager& config, bool present);
};

}  // namespace boron::studio
