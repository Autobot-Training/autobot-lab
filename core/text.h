#pragma once

#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <utility>

// What the app says. The sentences are in assets/text/en.json, built into the program; the code only decides when
// one appears and with which values.
namespace boron::core {

struct TextValue {
    std::string_view name;   // of the {placeholder}
    std::string value;
    TextValue(std::string_view n, std::string v) : name(n), value(std::move(v)) {}
    TextValue(std::string_view n, std::integral auto v) : name(n), value(std::to_string(v)) {}
};

// The text of `key`, such as "connect_brain.title", with the values filled in. For a text with "one" and "other",
// the value named count decides which. An unknown key comes back as it is, so that a mistake is seen but harmless.
std::string Say(std::string_view key, std::initializer_list<TextValue> values = {});

// A text without values, such as a label. The result stays valid; an unknown key comes back as it is.
const char* Word(std::string_view key);

struct TextEntry {
    std::string one;         // empty = the same for any number
    std::string other;
};
// All of them by key.
const std::map<std::string, TextEntry, std::less<>>& AllTexts();

}  // namespace boron::core
