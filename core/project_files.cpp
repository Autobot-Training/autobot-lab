#include "core/project_files.h"

#include "core/disk_check.h"
#include "core/file_io.h"
#include "core/scene_json.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace boron::core {

bool WriteProjectFiles(const ProjectData& p, const std::filesystem::path& folder, std::string& out_error) {
    if (p.terrain_heights.size() != static_cast<size_t>(p.terrain_width) * p.terrain_height) {
        out_error = "Terrain size does not match its grid.";
        return false;
    }
    std::string json;
    try {
        json = ProjectToJson(p).dump(2) + "\n";
    } catch (const std::exception& ex) {
        out_error = std::string("Could not encode project: ") + ex.what();
        return false;
    }
    const std::string_view heights(reinterpret_cast<const char*>(p.terrain_heights.data()), p.terrain_heights.size() * sizeof(float));
    // Both are written before either is replaced, so a full disk never leaves half a project.
    const auto json_file = folder / "project.json", terrain_file = folder / "terrain.bin";
    if (!HasRoom(folder, json.size() + heights.size(), out_error)) return false;
    return WriteNew(terrain_file, heights, out_error) && WriteNew(json_file, json, out_error) &&
           PutInPlace(terrain_file, out_error) && PutInPlace(json_file, out_error);
}

bool ReadProjectFiles(const std::filesystem::path& json_file, ProjectData& out, std::string& out_error) {
    std::string text;
    if (!ReadFile(json_file, text, out_error)) return false;
    ProjectData p;
    try {
        if (!ProjectFromJson(nlohmann::json::parse(text), p, out_error)) return false;
    } catch (const std::exception& ex) {
        out_error = std::string("Invalid project.json: ") + ex.what();
        return false;
    }
    std::string bytes;
    const size_t cells = static_cast<size_t>(p.terrain_width) * p.terrain_height;
    bool good = ReadFile(json_file.parent_path() / "terrain.bin", bytes, out_error) && bytes.size() == cells * sizeof(float);
    if (good) {
        p.terrain_heights.resize(cells);
        if (cells) std::memcpy(p.terrain_heights.data(), bytes.data(), bytes.size());
        good = std::all_of(p.terrain_heights.begin(), p.terrain_heights.end(), [](float h) { return std::isfinite(h); });
    }
    if (!good) {
        // Opening it with flat ground would let the next save destroy the real terrain.
        out_error = "terrain.bin is missing or damaged in: " + json_file.parent_path().string();
        return false;
    }
    out = std::move(p);
    return true;
}

}  // namespace boron::core
