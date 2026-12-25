#pragma once

#include "core/training_check.h"

#include <cstdint>
#include <string>
#include <vector>

namespace boron::studio {

struct GlbModel;

// The rules of ai/SAFETY.md, section 1. They only count for a new import: a project always opens.
struct ImportLimits {
    uint64_t file_bytes = 500'000'000;
    size_t triangles = 5'000'000;
    uint64_t memory = 0;  // that is free on this computer, 0 = not known
};
ImportLimits LimitsOfThisComputer();

// Why it cannot be imported, or nothing.
std::string TooLargeFile(const std::string& name, uint64_t bytes, const ImportLimits& limits);
std::string TooManyTriangles(const std::string& name, size_t triangles, const ImportLimits& limits);

// A model that is about to be added, with the choices made so far.
struct ModelPlan {
    uint64_t file_bytes = 0;
    size_t triangles = 0;
    size_t pieces = 1;        // that become separate objects
    size_t smaller_images = 0;
    float longest_side = 1;   // metres
};
enum class ModelNote : uint8_t { FileSize, Triangles, Pieces, Small, Large, Images };
struct ModelWarning {
    ModelNote about;
    std::string text;
};
std::vector<ModelWarning> CheckModel(const ModelPlan& plan);
// Of what makes a project slow: its file and its triangles.
bool IsHeavy(const GlbModel& model);

}  // namespace boron::studio
