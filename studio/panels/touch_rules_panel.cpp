#include "studio/panels/touch_rules_panel.h"

#include "core/scene_ops.h"
#include "core/touch_rules.h"
#include "studio/ui/components.h"

#include <algorithm>
#include <array>
#include <string>

namespace boron::studio {

using namespace ui;
using core::TouchRule;

namespace {

constexpr float kCellW = 82.0f;
constexpr size_t kMostRows = 8;  // more of them scroll

struct RuleLook {
    const char* text;
    ImVec4 color;
};
RuleLook LookOf(TouchRule rule) {
    switch (rule) {
        case TouchRule::LosePoints: return {"Lose Points", tokens::Warning};
        case TouchRule::Crash: return {"Crash", tokens::BannerErrorText};
        default: return {"Allowed", tokens::Success};
    }
}

bool RuleCell(const char* id, TouchRule* rule, TouchRule automatic) {
    static constexpr std::array kRules = {TouchRule::Automatic, TouchRule::Allowed, TouchRule::LosePoints, TouchRule::Crash};
    const RuleLook guess = LookOf(automatic);
    const std::string automatic_text = std::string("Automatic: ") + guess.text;
    std::array<ColorOption, kRules.size()> options{ColorOption{automatic_text, guess.color, guess.text, true}};
    for (size_t i = 1; i < kRules.size(); ++i) options[i] = {LookOf(kRules[i]).text, LookOf(kRules[i]).color};
    int at = static_cast<int>(std::find(kRules.begin(), kRules.end(), *rule) - kRules.begin());
    if (!ColorSelect(id, &at, options, kCellW)) return false;
    *rule = kRules[static_cast<size_t>(at)];
    return true;
}

void LabelBeside(std::string_view text, float cell_h, float y) {
    ImGui::SetCursorPosY(y + std::floor((cell_h - MeasureText(TextVariant::Label, text).y) * 0.5f));
    ShortText(TextVariant::Label, TextTone::Secondary, text, std::max(20.0f, ImGui::GetContentRegionAvail().x - 2 * kCellW - 2 * tokens::SpaceSm));
}

}  // namespace

bool TouchRulesTable(core::ProjectData& p) {
    if (p.parts.empty()) {
        Text(TextVariant::Label, TextTone::Disabled, "The robot has no parts yet");
        return false;
    }
    bool changed = false;
    const auto automatic = core::AutomaticTouchRules(p);
    const float row_h = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    const bool scrolls = p.parts.size() > kMostRows;
    const auto columns = [] {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        return std::array{right - 2 * kCellW - tokens::SpaceSm, right - kCellW};
    };

    ImGui::PushID("touch_table");
    const float bar = scrolls ? ImGui::GetStyle().ScrollbarSize : 0;
    const float head_y = ImGui::GetCursorPosY();
    const auto head = columns();
    Text(TextVariant::Label, TextTone::Disabled, "Part");
    ImGui::SetCursorPos(ImVec2(head[0] - bar, head_y));
    Text(TextVariant::Label, TextTone::Disabled, "Ground");
    ImGui::SetCursorPos(ImVec2(head[1] - bar, head_y));
    Text(TextVariant::Label, TextTone::Disabled, "Objects");

    if (scrolls) ImGui::BeginChild("##rows", ImVec2(0, row_h * (static_cast<float>(kMostRows) + 0.5f)));
    for (size_t i = 0; i < p.parts.size(); ++i) {
        auto& part = p.parts[i];
        ImGui::PushID(part.id.c_str());
        const float y = ImGui::GetCursorPosY();
        const auto x = columns();
        LabelBeside(part.name, ImGui::GetFrameHeight(), y);
        ImGui::SetCursorPos(ImVec2(x[0], y));
        bool c = RuleCell("##ground", &part.touch_ground, automatic[i].ground);
        ImGui::SetCursorPos(ImVec2(x[1], y));
        c |= RuleCell("##objects", &part.touch_objects, automatic[i].objects);
        if (c) {  // a mirrored part stays like its partner
            if (auto* partner = core::FindPart(p, part.symmetry_partner_id)) {
                partner->touch_ground = part.touch_ground;
                partner->touch_objects = part.touch_objects;
            }
        }
        changed |= c;
        ImGui::PopID();
    }
    if (scrolls) ImGui::EndChild();
    if (core::ChosenTouchRules(p) > 0 && Button("Reset to Automatic", {.size = ButtonSize::Sm, .tooltip = "Goes back to Boron's guess for every part"})) {
        for (auto& part : p.parts) part.touch_ground = part.touch_objects = TouchRule::Automatic;
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

bool TouchRulesCard(const core::ProjectData& p, core::RobotPart& part) {
    const auto index = static_cast<size_t>(&part - p.parts.data());
    const core::TouchRules automatic = core::AutomaticTouchRules(p)[index];
    bool changed = false;
    CardBox("##touch", "Touch Rules", [&] {
        const auto row = [&](const char* label, TouchRule* rule, TouchRule guess) {
            const float y = ImGui::GetCursorPosY(), right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            LabelBeside(label, ImGui::GetFrameHeight(), y);
            ImGui::SetCursorPos(ImVec2(right - kCellW, y));
            changed |= RuleCell((std::string("##") + label).c_str(), rule, guess);
        };
        row("Touches Ground", &part.touch_ground, automatic.ground);
        row("Touches Objects", &part.touch_objects, automatic.objects);
    });
    return changed;
}

}  // namespace boron::studio
