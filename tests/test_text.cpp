#include "core/text.h"

#include "core/file_io.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <regex>
#include <set>

using namespace boron::core;
namespace fs = std::filesystem;

namespace {

std::set<std::string> Placeholders(const std::string& text) {
    static const std::regex kName(R"(\{([^{}]*)\})");
    std::set<std::string> out;
    for (std::sregex_iterator it(text.begin(), text.end(), kName), end; it != end; ++it) out.insert((*it)[1]);
    return out;
}

// Every Say(...) and Word(...) in the sources: what stands between its parentheses. One inside another is a call of its own.
std::vector<std::string> Calls(const std::string& code) {
    std::vector<std::string> out;
    static const std::regex kSay(R"(\b(?:Say|Word)\()");
    for (std::sregex_iterator it(code.begin(), code.end(), kSay), end; it != end; ++it) {
        const size_t from = static_cast<size_t>(it->position() + it->length());
        int depth = 1;
        bool quoted = false;
        size_t at = from;
        for (; at < code.size() && depth > 0; ++at) {
            if (code[at] == '"' && code[at - 1] != '\\') quoted = !quoted;
            else if (!quoted) depth += code[at] == '(' ? 1 : code[at] == ')' ? -1 : 0;
        }
        std::string call = code.substr(from, at - 1 - from);
        for (const std::string& inner : Calls(call)) {
            if (const size_t found = call.find("(" + inner); found != std::string::npos) call.erase(found, inner.size() + 1);
        }
        out.push_back(std::move(call));
    }
    return out;
}

}  // namespace

TEST_CASE("Texts get their values, and mistakes stay harmless") {
    CHECK(Say("connect_brain.title") == "Connect Brain");
    CHECK(Say("connect_brain.different.sensor_range", {{"now", "40"}, {"trained", "50"}}) == "sees 40 m far, trained with 50 m");
    CHECK(Say("connect_brain.summary.blocked", {{"count", 1}}) == "1 row needs another choice.");
    CHECK(Say("connect_brain.summary.blocked", {{"count", 0}}) == "0 rows need another choice.");
    CHECK(Say("connect_brain.summary.blocked", {{"count", 11}}) == "11 rows need another choice.");
    // A name the user chose is never taken for a placeholder.
    CHECK(Say("connect_brain.blocked.wrong_kind", {{"now", "{trained}"}, {"trained", "x"}}) == "This is {trained}, the brain expects x");
    CHECK(Say("connect_brain.different.position") == "sits {distance} m from where it was");
    CHECK(Say("training.check.little_memory_free", {{"count", 1}, {"needed", "8 GB"}, {"free", "2 GB"}}) ==
          "1 instance needs about 8 GB of memory. Only 2 GB is free, so the computer may freeze. Close other programs.");
    CHECK(Say("brain.misfit.wrong_size", {{"count", 1}, {"signal", "Belly"}, {"now", 3}}) == "it reads 1 value from Belly, not 3");
    CHECK(Say("change.group.rewards", {{"changes", "Alive from 0 to 1"}}) == "Rewards: Alive from 0 to 1. The score may drop at first.");
    CHECK(Say("no.such.text", {{"now", 1}}) == "no.such.text");
    CHECK(Word("setting.crash") == std::string("Crash Pen"));
    CHECK(Word("no.such.text") == std::string("no.such.text"));
    CHECK(Say("connect_brain") == "connect_brain");
}

TEST_CASE("Every text is used, and every use has a text and its values") {
    std::set<std::string> used, groups;
    for (const auto& [key, text] : AllTexts()) groups.insert(key.substr(0, key.find('.')));
    size_t calls = 0;
    static const std::regex kKey(R"re("([a-z0-9_]+(?:\.[a-z0-9_]+)+)")re"), kValue(R"re(\{\s*"([a-z_]+)"\s*,)re");
    for (const char* folder : {"core", "studio"}) {
        for (const auto& entry : fs::recursive_directory_iterator(fs::path(BORON_SOURCE) / folder)) {
            const auto name = entry.path().filename().string();
            if (entry.path().extension() != ".cpp" || name == "text.cpp") continue;
            std::string code, err;
            REQUIRE(ReadFile(entry.path(), code, err));
            // Also the keys in a table, which a call reads later.
            for (std::sregex_iterator it(code.begin(), code.end(), kKey), end; it != end; ++it) {
                const std::string key = (*it)[1];
                static const std::regex kFile(R"(.*\.(json|log|py))");
                if (!groups.contains(key.substr(0, key.find('.'))) || std::regex_match(key, kFile)) continue;
                CAPTURE(name);
                CAPTURE(key);
                CHECK(AllTexts().contains(key));
                used.insert(key);
            }
            static const std::regex kHidden(R"(\bSay\(\s*\w+\s*[,)])");
            CHECK_MESSAGE(!std::regex_search(code, kHidden), name << ": write the key out, so that this test can check its values");
            for (const std::string& call : Calls(code)) {
                ++calls;
                CAPTURE(name);
                CAPTURE(call);
                std::set<std::string> values;
                for (std::sregex_iterator it(call.begin(), call.end(), kValue), end; it != end; ++it) values.insert((*it)[1]);
                size_t keys = 0;
                for (std::sregex_iterator it(call.begin(), call.end(), kKey), end; it != end; ++it, ++keys) {
                    const std::string key = (*it)[1];
                    CAPTURE(key);
                    used.insert(key);
                    const auto text = AllTexts().find(key);
                    CHECK(text != AllTexts().end());
                    if (text == AllTexts().end()) continue;
                    auto needed = Placeholders(text->second.other);
                    needed.merge(Placeholders(text->second.one));
                    if (!text->second.one.empty()) needed.insert("count");
                    CHECK(needed == values);
                }
            }
        }
    }
    CHECK(calls > 40);
    for (const auto& [key, text] : AllTexts()) {
        CAPTURE(key);
        CHECK(used.contains(key));
        CHECK_FALSE(text.other.empty());
    }
    // The same name twice in the file would silently replace the first.
    std::string file, err;
    REQUIRE(ReadFile(fs::path(BORON_SOURCE) / "assets" / "text" / "en.json", file, err));
    std::vector<std::set<std::string>> open;
    const auto seen = nlohmann::json::parse(file, [&](int, nlohmann::json::parse_event_t event, nlohmann::json& value) {
        using Event = nlohmann::json::parse_event_t;
        if (event == Event::object_start) open.emplace_back();
        if (event == Event::object_end) open.pop_back();
        if (event == Event::key) CHECK_MESSAGE(open.back().insert(value.get<std::string>()).second, value.get<std::string>());
        return true;
    });
    CHECK(seen.is_object());
}
