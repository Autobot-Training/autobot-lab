#include "studio/glb_model.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace autobot::studio {

namespace {

constexpr size_t kHeaderBytes = 84;    // 80 bytes of free text, then the triangle count
constexpr size_t kTriangleBytes = 50;  // normal, 3 corners, 2 spare bytes
constexpr size_t kMaxTriangles = 16'000'000;

uint32_t U32(const char* p) {
    const auto b = [&](int i) { return static_cast<uint32_t>(static_cast<unsigned char>(p[i])) << (8 * i); };
    return b(0) | b(1) | b(2) | b(3);
}

float F32(const char* p) {
    const uint32_t bits = U32(p);
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Normals come from the corner order: the ones in the file are often zero or wrong.
void AddTriangle(MeshData& mesh, const glm::vec3 (&corner)[3]) {
    const glm::vec3 n = glm::cross(corner[1] - corner[0], corner[2] - corner[0]);
    const float len = glm::length(n);
    if (!(len > 0) || !std::isfinite(len)) return;  // no area, nothing to draw
    for (const glm::vec3& c : corner) {
        Vertex v;
        v.pos = c;
        v.normal = n / len;
        mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
        mesh.vertices.push_back(v);
    }
}

bool ReadBinary(std::string_view bytes, MeshData& mesh, std::string& err) {
    const size_t count = U32(bytes.data() + 80);
    if (count > (bytes.size() - kHeaderBytes) / kTriangleBytes) {
        err = "Not a valid .stl file, or part of it is missing";
        return false;
    }
    if (count > kMaxTriangles) {
        err = "Model has too many triangles";
        return false;
    }
    mesh.vertices.reserve(count * 3);
    mesh.indices.reserve(count * 3);
    for (size_t i = 0; i < count; ++i) {
        const char* p = bytes.data() + kHeaderBytes + i * kTriangleBytes + 12;  // after the normal
        glm::vec3 corner[3];
        for (glm::vec3& c : corner) {
            c = {F32(p), F32(p + 4), F32(p + 8)};
            p += 12;
            if (!Finite(c)) {
                err = "Model has invalid coordinates";
                return false;
            }
        }
        AddTriangle(mesh, corner);
    }
    return true;
}

// Splits text into words, and can take the rest of a line for names that contain spaces.
class Words {
public:
    explicit Words(std::string_view text) : text_(text) {}

    std::string Next() {
        while (at_ < text_.size() && Space(text_[at_])) ++at_;
        std::string word;
        while (at_ < text_.size() && !Space(text_[at_])) word += text_[at_++];
        return word;
    }
    std::string Keyword() {
        std::string word = Next();
        std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return word;
    }
    // Kept to plain ASCII, because project files must be valid UTF-8 and old CAD tools write other encodings.
    std::string RestOfLine() {
        std::string line;
        while (at_ < text_.size() && text_[at_] != '\n' && text_[at_] != '\r') {
            const auto c = static_cast<unsigned char>(text_[at_++]);
            if (line.size() < 64 && !(line.empty() && Space(static_cast<char>(c)))) line += c >= 32 && c < 127 ? static_cast<char>(c) : '_';
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        return line;
    }
    bool Number(float& out) {
        const std::string word = Next();
        char* end = nullptr;
        out = std::strtof(word.c_str(), &end);
        return !word.empty() && *end == '\0' && std::isfinite(out);
    }

private:
    static bool Space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
    std::string_view text_;
    size_t at_ = 0;
};

struct Solid {
    std::string name;
    MeshData mesh;
};

bool ReadText(std::string_view text, std::vector<Solid>& solids, std::string& err) {
    err = "Not a valid .stl file, or part of it is missing";
    Words words(text);
    bool in_solid = false, in_facet = false;
    size_t corners = 0, triangles = 0;
    glm::vec3 corner[3];
    for (std::string word = words.Keyword(); !word.empty(); word = words.Keyword()) {
        if (word == "solid") {
            if (in_solid) return false;
            in_solid = true;
            solids.push_back({words.RestOfLine(), {}});
        } else if (word == "endsolid") {
            if (!in_solid || in_facet) return false;
            in_solid = false;
            words.RestOfLine();
        } else if (word == "facet") {
            if (!in_solid || in_facet) return false;
            in_facet = true;
            corners = 0;
            words.RestOfLine();  // the normal
        } else if (word == "vertex") {
            if (!in_facet || corners == 3) return false;
            glm::vec3& c = corner[corners++];
            if (!words.Number(c.x) || !words.Number(c.y) || !words.Number(c.z)) return false;
        } else if (word == "endfacet") {
            if (!in_facet || corners != 3) return false;
            in_facet = false;
            if (++triangles > kMaxTriangles) {
                err = "Model has too many triangles";
                return false;
            }
            AddTriangle(solids.back().mesh, corner);
        } else if (word != "outer" && word != "loop" && word != "endloop") {
            return false;
        }
    }
    if (in_solid || solids.empty()) return false;  // cut off
    err.clear();
    return true;
}

bool LooksLikeText(std::string_view bytes) {
    // Many binary files also start with "solid", so an exact size match wins.
    if (bytes.size() >= kHeaderBytes && bytes.size() == kHeaderBytes + size_t{U32(bytes.data() + 80)} * kTriangleBytes) return false;
    return Words(bytes.substr(0, 256)).Keyword() == "solid" && bytes.substr(0, 4096).find('\0') == std::string_view::npos;
}

}  // namespace

bool ParseStl(std::string_view bytes, const std::string& name, GlbModel& out, std::string& out_error) {
    std::vector<Solid> solids;
    if (LooksLikeText(bytes)) {
        if (!ReadText(bytes, solids, out_error)) return false;
    } else {
        if (bytes.size() < kHeaderBytes) {
            out_error = "Not a valid .stl file, or part of it is missing";
            return false;
        }
        solids.emplace_back();
        if (!ReadBinary(bytes, solids.back().mesh, out_error)) return false;
    }

    GlbModel model;
    for (size_t i = 0; i < solids.size(); ++i) {
        Solid& solid = solids[i];
        if (solid.mesh.indices.empty()) continue;
        GlbNode node;
        node.index = static_cast<int>(i);
        node.name = solid.name.empty() ? name : solid.name;
        node.lo = node.hi = solid.mesh.vertices.front().pos;
        for (const Vertex& v : solid.mesh.vertices) {
            node.lo = glm::min(node.lo, v.pos);
            node.hi = glm::max(node.hi, v.pos);
        }
        model.lo = model.nodes.empty() ? node.lo : glm::min(model.lo, node.lo);
        model.hi = model.nodes.empty() ? node.hi : glm::max(model.hi, node.hi);
        model.triangles += solid.mesh.indices.size() / 3;
        node.primitives.emplace_back();
        node.primitives.back().mesh = std::move(solid.mesh);
        model.nodes.push_back(std::move(node));
    }
    if (model.triangles == 0) {
        out_error = "Model contains no triangles";
        return false;
    }
    out = std::move(model);
    return true;
}

}  // namespace autobot::studio
