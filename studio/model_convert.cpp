#include "studio/model_convert.h"

#include "studio/package.h"

#include <nlohmann/json.hpp>

#define TINYGLTF_NO_INCLUDE_JSON
#define TINYGLTF_NO_STB_IMAGE_WRITE
#include <tiny_gltf.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace autobot::studio {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr size_t kMaxBytes = 1024ull * 1024 * 1024;
constexpr size_t kMaxCorners = 48'000'000;

std::optional<std::string> ReadWhole(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    const auto size = fs::file_size(file, ec);
    if (ec || size > kMaxBytes) return std::nullopt;
    std::string bytes(static_cast<size_t>(size), '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return std::nullopt;
    return bytes;
}

bool ReadModelText(const fs::path& file, std::string& out, std::string& err) {
    std::error_code ec;
    if (fs::file_size(file, ec) > kMaxBytes && !ec) {
        err = "Model is larger than 1 GB";
        return false;
    }
    auto text = ReadWhole(file);
    if (!text || text->empty()) {
        err = "Could not read " + file.filename().string();
        return false;
    }
    out = std::move(*text);
    return true;
}

// Reads a file the model refers to. Paths that leave the model's folder, such as "C:\Users\me\wood.png"
// from the author's computer, are looked up by file name next to the model instead.
std::optional<std::string> ReadBeside(const fs::path& model, std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    std::error_code ec;
    const fs::path dir = fs::canonical(fs::absolute(model, ec).parent_path(), ec);
    if (ec) return std::nullopt;
    for (const std::string& rel : {name, fs::path(name).filename().string()}) {
        if (!IsSafeRelativePath(rel)) continue;
        const fs::path found = fs::canonical(dir / rel, ec);  // a link must not lead out of the folder either
        if (ec || !IsSafeRelativePath(found.lexically_relative(dir).generic_string())) continue;
        if (auto bytes = ReadWhole(found)) return bytes;
    }
    return std::nullopt;
}

// Appends to the binary chunk and returns the new buffer view's index.
int AddView(json& doc, std::string& bin, const void* data, size_t size) {
    while (bin.size() % 4) bin += '\0';
    json& views = doc["bufferViews"];
    views.push_back({{"buffer", 0}, {"byteOffset", bin.size()}, {"byteLength", size}});
    bin.append(static_cast<const char*>(data), size);
    return static_cast<int>(views.size()) - 1;
}

json PackedImage(json& doc, std::string& bin, const std::string& bytes) {
    const bool jpeg = bytes.starts_with("\xFF\xD8");
    return {{"bufferView", AddView(doc, bin, bytes.data(), bytes.size())}, {"mimeType", jpeg ? "image/jpeg" : "image/png"}};
}

bool WriteGlb(json& doc, std::string& bin, std::string& out, std::string& err) {
    while (bin.size() % 4) bin += '\0';
    if (bin.empty()) doc.erase("buffers");
    else doc["buffers"] = json::array({{{"byteLength", bin.size()}}});
    std::string text = doc.dump(-1, ' ', false, json::error_handler_t::replace);  // names may not be UTF-8
    while (text.size() % 4) text += ' ';
    if (text.size() + bin.size() > kMaxBytes) {
        err = "Model is larger than 1 GB";
        return false;
    }
    const auto u32 = [&](size_t v) { for (int i = 0; i < 4; ++i) out += static_cast<char>((v >> (8 * i)) & 0xFF); };
    out = "glTF";
    u32(2);
    u32(12 + 8 + text.size() + (bin.empty() ? 0 : 8 + bin.size()));
    u32(text.size());
    out += "JSON" + text;
    if (!bin.empty()) {
        u32(bin.size());
        out.append("BIN\0", 4);
        out += bin;
    }
    return true;
}

// ---- .obj ----

using Tokens = std::vector<std::string_view>;

std::string_view Trim(std::string_view s) {
    while (!s.empty() && std::strchr(" \t\r", s.front())) s.remove_prefix(1);
    while (!s.empty() && std::strchr(" \t\r", s.back())) s.remove_suffix(1);
    return s;
}

// Calls fn(keyword, rest) for each line that is not empty or a comment.
template <typename Fn>
bool EachLine(std::string& text, Fn&& fn) {
    for (size_t at = text.find('\\'); at != std::string::npos; at = text.find('\\', at + 1)) {  // joined lines
        size_t end = at + 1;
        if (end < text.size() && text[end] == '\r') ++end;
        if (end < text.size() && text[end] == '\n') std::fill(text.begin() + static_cast<long>(at), text.begin() + static_cast<long>(end) + 1, ' ');
    }
    std::string_view all(text);
    while (!all.empty()) {
        const size_t end = all.find_first_of("\n\r");
        const std::string_view line = Trim(all.substr(0, end));
        all.remove_prefix(end == std::string_view::npos ? all.size() : end + 1);
        if (line.empty() || line.front() == '#') continue;
        const size_t gap = line.find_first_of(" \t");
        if (!fn(line.substr(0, gap), gap == std::string_view::npos ? std::string_view() : Trim(line.substr(gap)))) return false;
    }
    return true;
}

void Split(std::string_view s, Tokens& out) {
    out.clear();
    while (!(s = Trim(s)).empty()) {
        const size_t end = s.find_first_of(" \t");
        out.push_back(s.substr(0, end));
        s.remove_prefix(end == std::string_view::npos ? s.size() : end);
    }
}

bool Number(std::string_view s, float& out) {
    char buf[64];
    if (s.empty() || s.size() >= sizeof(buf)) return false;
    std::memcpy(buf, s.data(), s.size());
    buf[s.size()] = '\0';
    char* end = nullptr;
    out = std::strtof(buf, &end);
    return *end == '\0' && std::isfinite(out);
}

struct Material {
    std::array<float, 3> color = {1, 1, 1};
    std::string texture;
    bool cutout = false;
};

// "-s 2 2 1 -clamp on my wood.png" -> "my wood.png"
std::string TextureName(std::string_view s) {
    while (s.starts_with('-')) {
        Tokens t;
        Split(s, t);
        const std::string_view opt = t[0];
        size_t skip = 1;
        if (opt == "-o" || opt == "-s" || opt == "-t") {
            float f;
            while (skip < 4 && skip < t.size() && Number(t[skip], f)) ++skip;
        } else {
            skip = opt == "-mm" ? 3 : 2;
        }
        if (skip >= t.size()) return {};
        s.remove_prefix(static_cast<size_t>(t[skip].data() - s.data()));
    }
    return std::string(s);
}

void ReadMtl(std::string text, std::map<std::string, Material, std::less<>>& out) {
    Material* m = nullptr;
    Tokens t;
    EachLine(text, [&](std::string_view key, std::string_view rest) {
        if (key == "newmtl") m = &(out[std::string(rest)] = {});
        if (!m) return true;
        if (key == "Kd") {
            Split(rest, t);
            for (size_t i = 0; i < 3 && i < t.size(); ++i) if (float f; Number(t[i], f)) m->color[i] = std::clamp(f, 0.0f, 1.0f);
        } else if (key == "map_Kd") {
            m->texture = TextureName(rest);
        } else if (key == "map_d") {
            m->cutout = true;
        }
        return true;
    });
}

struct Corner {
    int v = -1, t = -1, n = -1;
    bool operator==(const Corner&) const = default;
};
struct CornerHash {
    size_t operator()(const Corner& c) const {
        size_t h = static_cast<size_t>(c.v);
        h = h * 1000003 ^ static_cast<size_t>(c.t);
        return h * 1000003 ^ static_cast<size_t>(c.n);
    }
};

struct Primitive {
    std::vector<Corner> corners;
    std::vector<uint32_t> indices;
    std::unordered_map<Corner, uint32_t, CornerHash> known;

    void Add(const Corner& c) {
        const auto [it, added] = known.try_emplace(c, static_cast<uint32_t>(corners.size()));
        if (added) corners.push_back(c);
        indices.push_back(it->second);
    }
};

struct Piece {
    std::string name;
    std::map<std::string, Primitive, std::less<>> by_material;
};

// Cuts a flat polygon, which may be concave, into triangles by clipping its ears.
void Triangulate(const std::vector<glm::vec3>& p, std::vector<std::array<size_t, 3>>& out) {
    out.clear();
    std::vector<size_t> left(p.size());
    for (size_t i = 0; i < p.size(); ++i) left[i] = i;
    glm::vec3 n(0);
    for (size_t i = 0; i < p.size(); ++i) n += glm::cross(p[i] - p[0], p[(i + 1) % p.size()] - p[0]);
    const auto turn = [&](size_t a, size_t b, size_t c) { return glm::dot(n, glm::cross(p[b] - p[a], p[c] - p[a])); };
    while (left.size() > 3 && p.size() <= 2000) {
        const size_t count = left.size();
        bool cut = false;
        for (size_t i = 0; i < count && !cut; ++i) {
            const size_t a = left[(i + count - 1) % count], b = left[i], c = left[(i + 1) % count];
            if (turn(a, b, c) <= 0) continue;
            const bool ear = std::none_of(left.begin(), left.end(), [&](size_t q) {
                return p[q] != p[a] && p[q] != p[b] && p[q] != p[c] && turn(a, b, q) >= 0 && turn(b, c, q) >= 0 && turn(c, a, q) >= 0;
            });
            if (!ear) continue;
            out.push_back({a, b, c});
            left.erase(left.begin() + static_cast<long>(i));
            cut = true;
        }
        if (!cut) break;  // crosses itself or has no area
    }
    for (size_t i = 1; i + 1 < left.size(); ++i) out.push_back({left[0], left[i], left[i + 1]});
}

class ObjReader {
public:
    bool Read(const fs::path& file, std::string text, std::string& err) {
        bool objects = false;  // files without "o" lines often name their pieces with "g"
        EachLine(text, [&](std::string_view key, std::string_view) { return !(objects = objects || key == "o"); });
        err = "Not a valid .obj file";
        return EachLine(text, [&](std::string_view key, std::string_view rest) {
            if (key == "v") return ReadVertex(rest);
            if (key == "vt") return ReadFloats(rest, 1, uvs);
            if (key == "vn") return ReadFloats(rest, 3, normals);
            if (key == "f") return ReadFace(rest, err);
            if (key == (objects ? "o" : "g")) piece_ = std::string(rest);
            if (key == "usemtl") material_ = std::string(rest);
            if (key == "mtllib") ReadLibraries(file, rest);
            return true;
        });
    }

    std::vector<glm::vec3> positions, colors, normals, uvs;
    std::vector<Piece> pieces;
    std::map<std::string, Material, std::less<>> materials;
    bool any_color = false;

private:
    bool ReadVertex(std::string_view rest) {
        Split(rest, tokens_);
        glm::vec3 p, c(1);
        if (tokens_.size() < 3) return false;
        for (int i = 0; i < 3; ++i) if (!Number(tokens_[static_cast<size_t>(i)], p[i])) return false;
        if (tokens_.size() == 6) {  // x y z r g b
            for (int i = 0; i < 3; ++i) if (!Number(tokens_[static_cast<size_t>(i) + 3], c[i])) return false;
            any_color = true;
        }
        positions.push_back(p);
        colors.push_back(glm::clamp(c, 0.0f, 1.0f));
        return true;
    }

    bool ReadFloats(std::string_view rest, size_t need, std::vector<glm::vec3>& out) {
        Split(rest, tokens_);
        glm::vec3 v(0);
        if (tokens_.size() < need) return false;
        // Some tools write "nan" normals for faces without area. Those must not lose the model.
        for (size_t i = 0; i < 3 && i < tokens_.size(); ++i) if (!Number(tokens_[i], v[static_cast<int>(i)])) v[static_cast<int>(i)] = 0;
        out.push_back(v);
        return true;
    }

    // "3", "3/1", "3//2" or "3/1/2". Counts from 1, or back from the latest when negative.
    bool ReadCorner(std::string_view s, Corner& c) const {
        int* const slots[3] = {&c.v, &c.t, &c.n};
        const size_t sizes[3] = {positions.size(), uvs.size(), normals.size()};
        for (int i = 0; i < 3; ++i) {
            const size_t end = s.find('/');
            const std::string part(s.substr(0, end));
            if (!part.empty()) {
                char* stop = nullptr;
                const long long n = std::strtoll(part.c_str(), &stop, 10);
                const auto size = static_cast<long long>(sizes[i]);
                const long long at = n < 0 ? size + n : n - 1;
                if (*stop != '\0' || at < 0 || at >= size) return false;
                *slots[i] = static_cast<int>(at);
            }
            if (end == std::string_view::npos) break;
            s.remove_prefix(end + 1);
        }
        return c.v >= 0;
    }

    bool ReadFace(std::string_view rest, std::string& err) {
        Split(rest, tokens_);
        face_.clear();
        outline_.clear();
        for (const std::string_view t : tokens_) {
            Corner c;
            if (!ReadCorner(t, c)) {
                err = "A face refers to a point that is not in the file";
                return false;
            }
            face_.push_back(c);
            outline_.push_back(positions[static_cast<size_t>(c.v)]);
        }
        if (face_.size() < 3) return true;
        Triangulate(outline_, triangles_);
        if ((corners_ += triangles_.size() * 3) > kMaxCorners) {
            err = "Model has too many triangles";
            return false;
        }
        Primitive& prim = Target();
        for (const auto& tri : triangles_) for (size_t i : tri) prim.Add(face_[i]);
        return true;
    }

    Primitive& Target() {
        const auto [it, added] = piece_index_.try_emplace(piece_, pieces.size());
        if (added) pieces.push_back({piece_, {}});
        return pieces[it->second].by_material[material_];
    }

    void ReadLibraries(const fs::path& file, std::string_view rest) {
        if (auto whole = ReadBeside(file, std::string(rest))) return ReadMtl(std::move(*whole), materials);  // may contain spaces
        Split(rest, tokens_);
        for (const std::string_view name : tokens_) {
            if (auto text = ReadBeside(file, std::string(name))) ReadMtl(std::move(*text), materials);
        }
    }

    std::string piece_, material_;
    std::map<std::string, size_t> piece_index_;
    Tokens tokens_;
    std::vector<Corner> face_;
    std::vector<glm::vec3> outline_;
    std::vector<std::array<size_t, 3>> triangles_;
    size_t corners_ = 0;
};

float ToLinear(float srgb) { return std::pow(srgb, 2.2f); }  // .glb stores linear colors

}  // namespace

bool ConvertGltf(const fs::path& file, std::string& out_glb, std::string& out_error) {
    std::string text;
    if (!ReadModelText(file, text, out_error)) return false;
    try {
        json doc = json::parse(text);
        text.clear();
        if (!doc.is_object() || !doc.contains("asset")) {
            out_error = "Not a valid .gltf file";
            return false;
        }
        std::string bin;
        std::vector<size_t> starts;
        for (const json& buffer : doc.value("buffers", json::array())) {
            const std::string uri = buffer.value("uri", "");
            std::string bytes;
            if (tinygltf::IsDataURI(uri)) {
                std::vector<unsigned char> data;
                std::string mime;
                if (!tinygltf::DecodeDataURI(&data, mime, uri, 0, false)) {
                    out_error = "The model's embedded data is damaged";
                    return false;
                }
                bytes.assign(data.begin(), data.end());
            } else {
                std::string name;
                tinygltf::URIDecode(uri, &name, nullptr);
                auto found = ReadBeside(file, name);
                if (!found) {
                    out_error = "\"" + (name.empty() ? "A data file" : name) + "\" is missing. Keep it in the same folder as the .gltf file";
                    return false;
                }
                bytes = std::move(*found);
            }
            if (bytes.size() < buffer.value("byteLength", size_t{0})) {
                out_error = "The model's data is incomplete";
                return false;
            }
            while (bin.size() % 4) bin += '\0';
            if (bin.size() + bytes.size() > kMaxBytes) {
                out_error = "Model is larger than 1 GB";
                return false;
            }
            starts.push_back(bin.size());
            bin += bytes;
        }
        if (doc.contains("bufferViews")) {
            for (json& view : doc["bufferViews"]) {
                view["byteOffset"] = view.value("byteOffset", size_t{0}) + starts.at(view.at("buffer").get<size_t>());
                view["buffer"] = 0;
            }
        }
        if (doc.contains("images")) {
            for (json& image : doc["images"]) {
                const std::string uri = image.value("uri", "");
                if (uri.empty() || tinygltf::IsDataURI(uri)) continue;
                std::string name;
                tinygltf::URIDecode(uri, &name, nullptr);
                if (const auto bytes = ReadBeside(file, name)) image = PackedImage(doc, bin, *bytes);
            }
        }
        return WriteGlb(doc, bin, out_glb, out_error);
    } catch (const std::exception&) {
        out_error = "Not a valid .gltf file";
        return false;
    }
}

bool ConvertObj(const fs::path& file, std::string& out_glb, std::string& out_error) {
    std::string text;
    if (!ReadModelText(file, text, out_error)) return false;
    ObjReader obj;
    if (!obj.Read(file, std::move(text), out_error)) return false;
    if (obj.pieces.empty()) {
        out_error = "Model contains no triangles";
        return false;
    }

    json doc = {{"asset", {{"version", "2.0"}, {"generator", "Autobot Lab"}}}, {"scene", 0}, {"bufferViews", json::array()},
                {"accessors", json::array()}, {"meshes", json::array()}, {"nodes", json::array()}};
    std::string bin;
    std::map<std::string, int> images, materials;
    const auto material = [&](const std::string& name) {
        const auto [it, added] = materials.try_emplace(name, static_cast<int>(materials.size()));
        if (!added) return it->second;
        const auto found = obj.materials.find(name);
        const Material m = found == obj.materials.end() ? Material{} : found->second;
        json out = {{"name", name}};
        json pbr = {{"baseColorFactor", {ToLinear(m.color[0]), ToLinear(m.color[1]), ToLinear(m.color[2]), 1}}};
        bool missing = found == obj.materials.end();
        if (!m.texture.empty()) {
            const auto [img, first] = images.try_emplace(m.texture, -1);
            if (first) {
                if (const auto bytes = ReadBeside(file, m.texture)) {
                    img->second = static_cast<int>(doc["images"].size());
                    json image = PackedImage(doc, bin, *bytes);
                    doc["images"].push_back(std::move(image));
                    doc["textures"].push_back({{"source", img->second}});
                }
            }
            if (img->second >= 0) {
                // Many exporters leave the color at grey or black when there is a texture.
                pbr = {{"baseColorTexture", {{"index", img->second}}}};
                if (m.cutout) out["alphaMode"] = "MASK";
            } else {
                missing = true;
            }
        }
        out["pbrMetallicRoughness"] = pbr;
        if (missing) out["extras"] = {{"missing", true}};
        doc["materials"].push_back(out);
        return it->second;
    };
    const auto accessor = [&](const std::vector<float>& values, int comps) {
        const int view = AddView(doc, bin, values.data(), values.size() * sizeof(float));
        doc["accessors"].push_back({{"bufferView", view}, {"componentType", 5126}, {"count", values.size() / static_cast<size_t>(comps)},
                                    {"type", comps == 2 ? "VEC2" : "VEC3"}});
        return doc["accessors"].size() - 1;
    };

    for (const Piece& piece : obj.pieces) {
        json prims = json::array();
        for (const auto& [name, prim] : piece.by_material) {
            std::vector<float> pos, nrm, uv, col;
            const auto put = [](std::vector<float>& out, const glm::vec3& v) { out.insert(out.end(), {v.x, v.y, v.z}); };
            const bool has_nrm = std::all_of(prim.corners.begin(), prim.corners.end(), [](const Corner& c) { return c.n >= 0; });
            const bool has_uv = std::any_of(prim.corners.begin(), prim.corners.end(), [](const Corner& c) { return c.t >= 0; });
            glm::vec3 lo(obj.positions[static_cast<size_t>(prim.corners.front().v)]), hi = lo;
            for (const Corner& c : prim.corners) {
                const glm::vec3 p = obj.positions[static_cast<size_t>(c.v)];
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
                put(pos, p);
                if (has_nrm) put(nrm, obj.normals[static_cast<size_t>(c.n)]);
                if (has_uv) {  // .obj counts v from the bottom of the image, .glb from the top
                    const glm::vec3 t = c.t >= 0 ? obj.uvs[static_cast<size_t>(c.t)] : glm::vec3(0);
                    uv.insert(uv.end(), {t.x, 1.0f - t.y});
                }
                if (obj.any_color) {
                    const glm::vec3 k = obj.colors[static_cast<size_t>(c.v)];
                    put(col, {ToLinear(k.x), ToLinear(k.y), ToLinear(k.z)});
                }
            }
            json attributes = {{"POSITION", accessor(pos, 3)}};
            doc["accessors"].back()["min"] = {lo.x, lo.y, lo.z};
            doc["accessors"].back()["max"] = {hi.x, hi.y, hi.z};
            if (has_nrm) attributes["NORMAL"] = accessor(nrm, 3);
            if (has_uv) attributes["TEXCOORD_0"] = accessor(uv, 2);
            if (obj.any_color) attributes["COLOR_0"] = accessor(col, 3);
            const int view = AddView(doc, bin, prim.indices.data(), prim.indices.size() * sizeof(uint32_t));
            doc["accessors"].push_back({{"bufferView", view}, {"componentType", 5125}, {"count", prim.indices.size()}, {"type", "SCALAR"}});
            json p = {{"attributes", attributes}, {"indices", doc["accessors"].size() - 1}};
            if (!name.empty()) p["material"] = material(name);
            prims.push_back(p);
            if (bin.size() > kMaxBytes) {
                out_error = "Model is larger than 1 GB";
                return false;
            }
        }
        doc["nodes"].push_back({{"name", piece.name.empty() ? file.stem().string() : piece.name}, {"mesh", doc["meshes"].size()}});
        doc["meshes"].push_back({{"primitives", prims}});
    }
    json roots = json::array();
    for (size_t i = 0; i < doc["nodes"].size(); ++i) roots.push_back(i);
    doc["scenes"] = json::array({{{"nodes", roots}}});
    return WriteGlb(doc, bin, out_glb, out_error);
}

}  // namespace autobot::studio
