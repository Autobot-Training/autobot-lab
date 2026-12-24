#include "core/progress.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string_view>

namespace boron::core {
namespace {

// time,update,episodes,score,goals,policy_loss,value_loss,exploration
constexpr size_t kColumns = 8;

std::optional<double> Number(std::string_view text) {
    const std::string number(text);
    char* end = nullptr;
    const double v = std::strtod(number.c_str(), &end);
    if (number.empty() || end != number.c_str() + number.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<ProgressPoint> ParseLine(std::string_view line) {
    std::array<double, kColumns> v{};
    for (size_t i = 0; i < kColumns; ++i) {
        const size_t comma = std::min(line.find(','), line.size());
        const auto number = Number(line.substr(0, comma));
        if (!number || (i + 1 < kColumns) != (comma < line.size())) return std::nullopt;
        v[i] = *number;
        line.remove_prefix(std::min(comma + 1, line.size()));
    }
    return ProgressPoint{static_cast<uint64_t>(std::max(0.0, v[2])), static_cast<float>(v[3]), static_cast<float>(v[4]),
                         static_cast<float>(v[6]), static_cast<float>(v[7])};
}

}  // namespace

bool ProgressReader::Update(const std::filesystem::path& file) {
    std::error_code ec;
    const uint64_t size = file.empty() ? 0 : std::filesystem::file_size(file, ec);
    const bool over = (file != file_ || (!ec && size < read_)) && !points_.empty();
    if (file != file_ || (!ec && size < read_)) {
        file_ = file;
        read_ = 0;
        points_.clear();
    }
    if (ec || size == read_) return over;
    std::ifstream in(file, std::ios::binary);
    std::string text(size - read_, '\0');
    if (!in.seekg(static_cast<std::streamoff>(read_)) || !in.read(text.data(), static_cast<std::streamsize>(text.size()))) return over;
    const size_t whole = text.rfind('\n');  // the last line may still be on its way
    if (whole == std::string::npos) return over;
    read_ += whole + 1;
    std::string_view rest(text.data(), whole + 1);
    while (!rest.empty()) {
        const size_t end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (const auto point = ParseLine(line); point && point->episodes > 0) points_.push_back(*point);  // not the names of the columns
        rest.remove_prefix(end + 1);
    }
    return true;
}

std::vector<float> ProgressReader::Curve(float ProgressPoint::* value, size_t count) const {
    std::vector<float> out;
    const size_t n = points_.size(), pieces = std::min(n, count);
    out.reserve(pieces);
    for (size_t i = 0; i < pieces; ++i) {
        const size_t from = i * n / pieces, to = (i + 1) * n / pieces;
        double sum = 0;
        for (size_t k = from; k < to; ++k) sum += static_cast<double>(points_[k].*value);
        out.push_back(static_cast<float>(sum / static_cast<double>(to - from)));
    }
    return out;
}

}  // namespace boron::core
