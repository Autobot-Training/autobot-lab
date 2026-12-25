#include "studio/panels/connect_brain_panel.h"

#include "studio/panels/training_look.h"
#include "studio/ui/components.h"

#include <algorithm>

namespace boron::studio {

using namespace ui;
using State = core::WireCheck::State;

void ConnectBrainPanel::Open(const core::ProjectData& now, const core::BrainFile& brain, core::ProjectData trained) {
    open_ = true;
    connected_ = false;
    error_.clear();
    brain_ = brain;
    trained_ = std::move(trained);
    slots_ = core::SlotsOf(trained_);
    targets_.clear();
    for (const auto& slot : slots_) targets_.push_back(core::TargetsFor(now, slot));
    wires_ = core::LoadWires(brain.Run(), trained_);
    Check(now);
    if (wires_.empty() || !Ready()) MatchAgain(now);
}

void ConnectBrainPanel::Check(const core::ProjectData& now) {
    checks_ = core::CheckWires(trained_, now, wires_);
    other_ = core::OtherDifferences(trained_, now, wires_);
}

void ConnectBrainPanel::MatchAgain(const core::ProjectData& now) {
    wires_ = core::SuggestWires(trained_, now);
    Check(now);
}

void ConnectBrainPanel::Choose(const core::ProjectData& now, size_t slot, const std::string& to) {
    core::SetWire(trained_, now, wires_, slot, to);
    Check(now);
}

bool ConnectBrainPanel::Ready() const {
    return !checks_.empty() && std::none_of(checks_.begin(), checks_.end(), [](const auto& c) { return c.state == State::Blocked; });
}

bool ConnectBrainPanel::Connect() {
    if (!Ready() || !core::SaveWires(brain_.Run(), trained_, wires_, error_)) return false;
    open_ = false;
    connected_ = true;
    return true;
}

void ConnectBrainPanel::Rows(const core::ProjectData& now, bool engines) {
    MatchHeader(engines ? "The brain controls" : "The brain reads", engines ? "Engine on your robot" : "Signal on your robot");
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].engine != engines) continue;
        Gap(tokens::SpaceXs);
        std::vector<std::string> options = {"Choose..."};
        int at = 0;
        for (const auto& target : targets_[i]) {
            options.push_back(target.name);
            if (target.id == wires_[i].to) at = static_cast<int>(options.size()) - 1;
        }
        const auto& check = checks_[i];
        const bool none = at == 0;
        const char* status = check.state == State::Ok ? "OK" : check.state == State::Guessed ? "Check This" : check.state == State::Different ? "Different" : none ? "Not Connected" : "Cannot Connect";
        const ImVec4 color = check.state == State::Ok ? tokens::Success : check.state == State::Guessed ? tokens::Accent : check.state == State::Different ? tokens::Warning : tokens::BannerErrorText;
        if (MatchRow(std::to_string(i).c_str(), {.name = slots_[i].name, .detail = slots_[i].detail, .status = status, .reason = check.text, .color = color}, &at, options)) {
            Choose(now, i, at == 0 ? std::string() : targets_[i][static_cast<size_t>(at) - 1].id);
        }
    }
}

void ConnectBrainPanel::Summary() const {
    const auto count = [&](State state) { return std::count_if(checks_.begin(), checks_.end(), [&](const auto& c) { return c.state == state; }); };
    const auto blocked = count(State::Blocked), guessed = count(State::Guessed);
    if (!error_.empty()) Notice(NoticeTone::Error, "Could not keep the connections: " + error_);
    else if (blocked) Notice(NoticeTone::Error, std::to_string(blocked) + (blocked == 1 ? " row needs" : " rows need") + " another choice.");
    else if (count(State::Different) || !other_.empty()) Notice(NoticeTone::Warning, "The brain can run, but may drive differently than in training. Run the success test.");
    else if (guessed) Notice(NoticeTone::Ok, "Everything fits. Boron chose " + std::to_string(guessed) + (guessed == 1 ? " row" : " rows") + " for you, have a look.");
    else Notice(NoticeTone::Ok, "Everything fits.");
    for (const auto& text : other_) {
        Gap(tokens::SpaceXs);
        Paragraph(TextVariant::Label, TextTone::Secondary, text);
    }
}

void ConnectBrainPanel::Render(const Editor& ed) {
    if (!open_) return;
    ModalCard("##connect_brain", "Connect Brain", &open_, 680, [&] {
        PropertyValue("Brain", core::BrainName(brain_) + (brain_.score ? ": " + ScoreText(*brain_.score) : ""));
        PropertyValue("Robot", ed.project.robot_name);
        Gap(tokens::SpaceSm);
        // A robot can have a lot of signals: they scroll, the buttons stay.
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::floor(ImGui::GetMainViewport()->Size.y * 0.55f)));
        ImGui::BeginChild("##rows", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
        Rows(ed.project, true);
        Gap(tokens::SpaceLg);
        Rows(ed.project, false);
        ImGui::EndChild();
        Gap(tokens::SpaceSm);
        Summary();
    }, [&] {
        if (Button("Connect", {.variant = ButtonVariant::Primary, .disabled = !Ready()}) && Connect()) ImGui::CloseCurrentPopup();
        ImGui::SameLine(0, tokens::SpaceSm);
        if (Button("Match Again", {.tooltip = "Go back to what Boron suggests"})) MatchAgain(ed.project);
        ImGui::SameLine(0, tokens::SpaceSm);
        if (Button("Cancel")) {
            open_ = false;
            ImGui::CloseCurrentPopup();
        }
    });
}

}  // namespace boron::studio
