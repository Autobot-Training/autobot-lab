#pragma once

#include <array>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace boron::core {
struct ProjectData;
}

namespace boron::studio {

// The explanation of one setting, from assets/help/settings.json. `higher` and `lower` say what changing it does.
struct SettingHelp {
    std::string title;  // the label of the setting
    std::string text, higher, lower;
};
struct SettingHelpSection {
    std::string title;
    std::vector<SettingHelp> items;
};
const std::vector<SettingHelpSection>& SettingHelpTexts();
const SettingHelp* FindSettingHelp(std::string_view title);

// Every setting of the project as text, by its label.
using SettingValues = std::map<std::string, std::string, std::less<>>;
SettingValues SettingValuesOf(const core::ProjectData& p);

// The Settings Help window: all settings on one page, opened at one of them by its question mark.
class SettingsHelp {
public:
    // Adds the question marks to the settings that `rows` draws.
    void Marks(const std::function<void()>& rows);
    // Without a title it opens at the top.
    void Open(std::string_view title = {});
    // `measured` are values that do not belong to the project, such as free memory.
    void Render(const core::ProjectData& p, const std::vector<std::pair<std::string, std::string>>& measured);

    bool IsOpen() const noexcept { return open_; }
    const std::string& Shown() const noexcept { return shown_; }

private:
    void RenderPage(const SettingValues& now, const SettingValues& defaults);

    bool open_ = false, raise_ = false;
    std::string shown_;  // the highlighted setting
    int jump_ = 0;       // frames left in which the page moves to it
    std::array<char, 64> search_{};
};

}  // namespace boron::studio
