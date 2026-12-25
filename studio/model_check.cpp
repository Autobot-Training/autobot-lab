#include "studio/model_check.h"

#include "core/device.h"
#include "core/text.h"
#include "studio/glb_model.h"

#include <cstdio>

namespace boron::studio {

using core::DiskText;
using core::Say;

namespace {

constexpr uint64_t kLargeFile = 100'000'000;
constexpr size_t kManyTriangles = 1'000'000, kManyPieces = 200;
constexpr float kSmall = 0.01f, kLarge = 1000.0f;  // metres

// 1,250,000
std::string Grouped(size_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

std::string Length(float metres) {
    char text[32];
    if (metres < kSmall) std::snprintf(text, sizeof(text), "%.2g mm", static_cast<double>(metres) * 1000);
    else std::snprintf(text, sizeof(text), "%.0f km", static_cast<double>(metres) / 1000);
    return text;
}

}  // namespace

ImportLimits LimitsOfThisComputer() {
    ImportLimits limits;
    limits.memory = core::ReadDevice(".").memory_free;
    return limits;
}

std::string TooLargeFile(const std::string& name, uint64_t bytes, const ImportLimits& limits) {
    if (bytes <= limits.file_bytes) return {};
    return Say("model.refused.file", {{"file", name}, {"size", DiskText(bytes)}, {"most", DiskText(limits.file_bytes)}});
}

std::string TooManyTriangles(const std::string& name, size_t triangles, const ImportLimits& limits) {
    if (triangles <= limits.triangles) return {};
    return Say("model.refused.triangles", {{"file", name}, {"triangles", Grouped(triangles)}, {"most", Grouped(limits.triangles)}});
}

std::vector<ModelWarning> CheckModel(const ModelPlan& m) {
    std::vector<ModelWarning> out;
    if (m.file_bytes > kLargeFile) out.push_back({ModelNote::FileSize, Say("model.check.file", {{"size", DiskText(m.file_bytes)}, {"limit", DiskText(kLargeFile)}})});
    if (m.triangles > kManyTriangles) out.push_back({ModelNote::Triangles, Say("model.check.triangles", {{"triangles", Grouped(m.triangles)}, {"limit", Grouped(kManyTriangles)}})});
    if (m.pieces > kManyPieces) out.push_back({ModelNote::Pieces, Say("model.check.pieces", {{"pieces", Grouped(m.pieces)}, {"limit", kManyPieces}})});
    if (m.longest_side < kSmall) out.push_back({ModelNote::Small, Say("model.check.small", {{"size", Length(m.longest_side)}})});
    if (m.longest_side > kLarge) out.push_back({ModelNote::Large, Say("model.check.large", {{"size", Length(m.longest_side)}})});
    if (m.smaller_images) out.push_back({ModelNote::Images, Say("model.check.images", {{"count", m.smaller_images}, {"side", kMaxShownImage}})});
    return out;
}

bool IsHeavy(const GlbModel& model) { return model.file_bytes > kLargeFile || model.triangles > kManyTriangles; }

}  // namespace boron::studio
