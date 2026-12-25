#include "studio/panels/brain_panel.h"

#include "core/brain_connections.h"
#include "core/text.h"
#include "studio/panels/training_look.h"
#include "studio/ui/components.h"

#include <algorithm>
#include <array>

namespace boron::studio {

using namespace ui;
using core::BrainFile;
using core::EpisodeEnd;

// ---- The list ----

void BrainChoice::Refresh(const core::ProjectData& p, bool now) {
    const auto time = std::chrono::steady_clock::now();
    if (project_ == p.project_dir && !now && time < next_) return;
    if (project_ != p.project_dir) *this = {};
    project_ = p.project_dir;
    next_ = time + std::chrono::seconds(2);
    brains_ = core::FindBrains(project_);
    if (const BrainFile* chosen = Chosen()) {
        std::error_code ec;
        const auto changed = std::filesystem::last_write_time(core::WiresFile(chosen->Run()), ec);
        if (const auto wires_time = ec ? std::filesystem::file_time_type{} : changed; wires_time != wires_time_) {
            wires_time_ = wires_time;
            Recheck();
        }
    }
}

void BrainChoice::Connect(const Editor& ed, const std::filesystem::path& trainings, ConnectBrainPanel& panel) const {
    const BrainFile* chosen = Chosen();
    if (!chosen) return;
    if (auto trained = core::TrainedProjectOf(*chosen, ed.project.project_dir, trainings)) panel.Open(ed.project, *chosen, std::move(*trained));
}

const BrainFile* BrainChoice::Chosen() const {
    if (brains_.empty()) return nullptr;
    const auto same = [&](const BrainFile& b) { return b.kind == kind_ && (kind_ == BrainFile::Kind::Newest ? b.Run() == chosen_.parent_path() : b.file == chosen_); };
    const auto it = std::find_if(brains_.begin(), brains_.end(), same);
    return it == brains_.end() ? &brains_.front() : &*it;  // an older one may be gone while a training goes on
}

void BrainChoice::Choose(size_t index) {
    chosen_ = brains_.at(index).file;
    kind_ = brains_[index].kind;
}

bool BrainChoice::Select(const char* id) {
    const BrainFile* chosen = Chosen();
    if (!chosen) return false;
    std::vector<std::string> names;
    std::vector<const char*> options;
    for (const auto& b : brains_) names.push_back(core::BrainName(b) + (b.score ? ": " + ScoreText(*b.score) : ""));
    for (const auto& n : names) options.push_back(n.c_str());
    int at = static_cast<int>(chosen - brains_.data());
    if (!PropertySelect(id, "Brain", &at, options, std::max(100.0f, ImGui::GetContentRegionAvail().x - 80))) return false;
    Choose(static_cast<size_t>(at));
    return true;
}

const core::BrainNet* BrainChoice::Net(const Editor& ed, const std::filesystem::path& trainings) {
    const BrainFile* chosen = Chosen();
    if (!chosen) {
        problem_.clear();
        checked_.clear();
        net_.reset();
        can_connect_ = false;
        return nullptr;
    }
    if (checked_ != chosen->file || revision_ != ed.Revision()) {
        checked_ = chosen->file;
        revision_ = ed.Revision();
        problem_.clear();
        net_ = core::NetOfBrain(*chosen, ed.project, trainings, problem_);
        can_connect_ = net_ ? net_->known : core::TrainedProjectOf(*chosen, ed.project.project_dir, trainings).has_value();
    }
    return net_ ? &*net_ : nullptr;
}

// ---- Preview ----

void BrainPanel::Update(const Editor& ed, PreviewSession& session, AppConfigManager& config) {
    choice_.Refresh(ed.project);
    if (const std::string error = session.TakeBrainError(); !error.empty()) error_ = error;
    const BrainFile* brain = choice_.Chosen();
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    if (!test_.Running() && test_.Finished() && (tested_revision_ != ed.Revision() || !brain || brain->file != tested_)) test_.Cancel();
    const bool drives = want_brain_ && error_.empty() && net;
    if (!drives) {
        session.Drive(nullptr);
        return;
    }
    if (session.BrainDrives() || !session.Sim()) return;
    const auto* python = config.Python().Active();
    if (!python) return;
    auto started = core::Brain::Start(python->path, brain->file, *net, 1, config.Python().Folder(), error_);
    if (started) session.Drive(std::move(started), &net->robot);
}

void BrainPanel::StartTest(const Editor& ed, AppConfigManager& config) {
    const BrainFile* brain = choice_.Chosen();
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    const auto* python = config.Python().Active();
    if (!brain || !net || !python) return;
    tested_ = brain->file;
    tested_revision_ = ed.Revision();
    test_.Start(net->robot, python->path, brain->file, *net, config.Python().Folder());
}

void BrainPanel::Results(const core::SuccessResult& r) {
    const auto of = [&](uint32_t n) { return std::to_string(n) + " of " + std::to_string(r.episodes); };
    const uint32_t good = r.Count(r.has_goal ? EpisodeEnd::Goal : EpisodeEnd::TimeUp);
    Notice(good * 10 >= r.episodes * 8 ? NoticeTone::Ok : good * 2 >= r.episodes ? NoticeTone::Warning : NoticeTone::Error,
           (r.has_goal ? "Reached the goal " : "Lasted the whole time ") + of(good) + " times.");
    Gap(tokens::SpaceXs);
    struct Row { EpisodeEnd end; const char* label; };
    static constexpr std::array kRows = {Row{EpisodeEnd::TimeUp, "Ran Out of Time"}, Row{EpisodeEnd::HitObject, "Hit an Object"}, Row{EpisodeEnd::HitGround, "Hit the Ground"},
                                         Row{EpisodeEnd::KillZone, "Entered a Kill Zone"}, Row{EpisodeEnd::Fell, "Fell off the Terrain"}, Row{EpisodeEnd::Unstable, "Physics Broke Down"}};
    for (const Row& row : kRows) if (r.Count(row.end) && (r.has_goal || row.end != EpisodeEnd::TimeUp)) PropertyValue(row.label, std::to_string(r.Count(row.end)));
    PropertyValue("Average Score", ScoreText(r.score));
}

void BrainPanel::Render(Editor& ed, PreviewSession& session, AppConfigManager& config) {
    const core::BrainNet* net = choice_.Net(ed, config.TrainingsDir());
    const bool python = config.Python().Active() != nullptr;
    const auto connect = [&] { choice_.Connect(ed, config.TrainingsDir(), connect_); };
    // An error about the brain, and the window where that can be put right.
    const auto problem = [&](const std::string& text) {
        if (!choice_.CanConnect()) Notice(NoticeTone::Error, text);
        else if (NoticeButton("##problem", NoticeTone::Error, text, core::Say("connect_brain.open_from_error"))) connect();
    };
    CardBox("##driver", "Who Drives", [&] {
        static constexpr std::array<std::string_view, 2> kDrivers = {"Me", "Brain"};
        int driver = want_brain_ ? 1 : 0;
        if (FilterPills("##who", kDrivers, &driver)) LetBrainDrive(driver == 1);
        if (!want_brain_) return;
        Gap(tokens::SpaceXs);
        const auto train = [&](const char* label) {
            Gap(tokens::SpaceXs);
            if (Button(label, {.size = ButtonSize::Sm})) ed.mode = StudioMode::Train;
        };
        if (choice_.All().empty()) {
            Notice(NoticeTone::Warning, "There is no trained brain yet. Train the robot first.");
            train("Open Train Mode");
            return;
        }
        if (choice_.Select("##brain")) {
            error_.clear();
            session.Drive(nullptr);  // the next Update() starts the new one
        }
        Gap(tokens::SpaceXs);
        if (!net) {
            problem(choice_.Problem());
        } else if (!python) {
            Notice(NoticeTone::Warning, config.Python().Finding() ? "Looking for a Python with PyTorch..." : "The brain needs a Python with PyTorch. You can set one up in Train Mode.");
            if (!config.Python().Finding()) train("Open Train Mode");
        } else if (!error_.empty()) {
            problem("The brain stopped: " + error_);
            Gap(tokens::SpaceXs);
            if (Button("Try Again", {.size = ButtonSize::Sm})) error_.clear();
        } else {
            Text(TextVariant::Label, TextTone::Secondary, session.BrainReady() ? "It does what it learned, without trying things out." : "Waking up the brain...");
            if (choice_.CanConnect()) {
                Gap(tokens::SpaceXs);
                if (Button(core::Say("connect_brain.open").c_str(), {.size = ButtonSize::Sm, .tooltip = core::Say("connect_brain.open_tip").c_str()})) connect();
            }
        }
    });
    connect_.Render(ed);
    if (connect_.TakeConnected()) {
        choice_.Recheck();
        error_.clear();
        test_.Cancel();
        session.Drive(nullptr);
        return;
    }
    if (!want_brain_ || !net || !python) return;
    CardBox("##success", "Success Test", [&] {
        if (test_.Running()) {
            Text(TextVariant::Label, TextTone::Secondary, "Episode " + std::to_string(test_.Finished()) + " of " + std::to_string(core::SuccessTester::kEpisodes) + "...");
            ProgressBar(static_cast<float>(test_.Finished()) / static_cast<float>(core::SuccessTester::kEpisodes));
            Gap(tokens::SpaceXs);
            if (Button("Cancel", {.size = ButtonSize::Sm})) test_.Cancel();
            return;
        }
        if (const auto* result = test_.Result()) {
            Results(*result);
        } else if (const std::string error = test_.Error(); !error.empty()) {
            Notice(NoticeTone::Error, "The test did not work: " + error);
        } else {
            Paragraph(TextVariant::Label, TextTone::Secondary, "Runs 100 episodes from different starts, as fast as this computer can.");
        }
        Gap(tokens::SpaceXs);
        if (Button(test_.Result() ? "Test Again" : "Start Test", {.size = ButtonSize::Sm})) StartTest(ed, config);
    });
}

}  // namespace boron::studio
