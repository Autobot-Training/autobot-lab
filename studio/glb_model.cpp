#include "studio/glb_model.h"

#include "core/text.h"
#include "core/training_check.h"
#include "studio/package.h"

#include <nlohmann/json.hpp>

#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_INCLUDE_JSON
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define STB_IMAGE_IMPLEMENTATION
#include <tiny_gltf.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>

namespace boron::studio {

namespace {

constexpr size_t kMaxFileBytes = 1024ull * 1024 * 1024;
constexpr size_t kMaxElements = 50'000'000;
constexpr int kMaxImageSide = 16384;

// Columns: where glTF X, Y and Z go. X is left, Y is up, Z is forward.
const glm::mat4 kFromGltf(glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 1, 0), glm::vec4(1, 0, 0, 0), glm::vec4(0, 0, 0, 1));

struct Accessor {
    size_t count = 0;
    int comps = 0;
    std::vector<float> values;

    glm::vec3 Vec3At(size_t i) const {
        const float* v = values.data() + i * static_cast<size_t>(comps);
        return {v[0], v[1], v[2]};
    }
};

template <typename T>
float Component(const unsigned char* src, bool normalized) {
    T v;
    std::memcpy(&v, src, sizeof(T));
    if constexpr (std::is_floating_point_v<T>) return v;
    const auto f = static_cast<float>(v);
    return normalized ? std::max(f / static_cast<float>(std::numeric_limits<T>::max()), -1.0f) : f;
}

const unsigned char* Locate(const tinygltf::Model& m, const tinygltf::Accessor& a, size_t& stride, size_t elem_bytes) {
    if (a.bufferView < 0 || static_cast<size_t>(a.bufferView) >= m.bufferViews.size() || a.sparse.isSparse) return nullptr;
    const auto& view = m.bufferViews[static_cast<size_t>(a.bufferView)];
    const int s = a.ByteStride(view);
    if (s <= 0 || view.buffer < 0 || static_cast<size_t>(view.buffer) >= m.buffers.size()) return nullptr;
    const auto& data = m.buffers[static_cast<size_t>(view.buffer)].data;
    stride = static_cast<size_t>(s);
    if (a.count == 0 || a.count > kMaxElements || view.byteOffset > data.size() || a.byteOffset > data.size()) return nullptr;
    const size_t start = view.byteOffset + a.byteOffset;
    if (start + (a.count - 1) * stride + elem_bytes > data.size()) return nullptr;
    return data.data() + start;
}

bool Read(const tinygltf::Model& m, int index, int min_comps, Accessor& out) {
    if (index < 0 || static_cast<size_t>(index) >= m.accessors.size()) return false;
    const auto& a = m.accessors[static_cast<size_t>(index)];
    const int comps = tinygltf::GetNumComponentsInType(static_cast<uint32_t>(a.type));
    const int bytes = tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(a.componentType));
    if (comps < min_comps || bytes <= 0) return false;
    size_t stride = 0;
    const unsigned char* src = Locate(m, a, stride, static_cast<size_t>(comps * bytes));
    if (!src) return false;
    out.count = a.count;
    out.comps = comps;
    out.values.resize(a.count * static_cast<size_t>(comps));
    for (size_t i = 0; i < a.count; ++i) {
        for (int c = 0; c < comps; ++c) {
            const unsigned char* p = src + i * stride + static_cast<size_t>(c * bytes);
            float v = 0;
            switch (a.componentType) {
                case TINYGLTF_COMPONENT_TYPE_FLOAT: v = Component<float>(p, false); break;
                case TINYGLTF_COMPONENT_TYPE_BYTE: v = Component<int8_t>(p, a.normalized); break;
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: v = Component<uint8_t>(p, a.normalized); break;
                case TINYGLTF_COMPONENT_TYPE_SHORT: v = Component<int16_t>(p, a.normalized); break;
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: v = Component<uint16_t>(p, a.normalized); break;
                default: return false;
            }
            if (!std::isfinite(v)) return false;
            out.values[i * static_cast<size_t>(comps) + static_cast<size_t>(c)] = v;
        }
    }
    return true;
}

bool ReadIndices(const tinygltf::Model& m, int index, std::vector<uint32_t>& out) {
    if (static_cast<size_t>(index) >= m.accessors.size()) return false;
    const auto& a = m.accessors[static_cast<size_t>(index)];
    const int bytes = tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(a.componentType));
    if (a.type != TINYGLTF_TYPE_SCALAR || (bytes != 1 && bytes != 2 && bytes != 4)) return false;
    size_t stride = 0;
    const unsigned char* src = Locate(m, a, stride, static_cast<size_t>(bytes));
    if (!src) return false;
    out.resize(a.count);
    for (size_t i = 0; i < a.count; ++i) {
        uint32_t v = 0;
        for (int b = 0; b < bytes; ++b) v |= static_cast<uint32_t>(src[i * stride + static_cast<size_t>(b)]) << (8 * b);
        out[i] = v;
    }
    return true;
}

glm::mat4 LocalMatrix(const tinygltf::Node& n) {
    glm::mat4 m(1.0f);
    if (n.matrix.size() == 16) {
        for (int i = 0; i < 16; ++i) m[i / 4][i % 4] = static_cast<float>(n.matrix[static_cast<size_t>(i)]);
        return m;
    }
    const auto f = [](const std::vector<double>& v, size_t i) { return static_cast<float>(v[i]); };
    glm::mat4 t(1.0f), r(1.0f), s(1.0f);
    if (n.translation.size() == 3) t[3] = {f(n.translation, 0), f(n.translation, 1), f(n.translation, 2), 1};
    if (n.rotation.size() == 4) {
        const glm::quat q(f(n.rotation, 3), f(n.rotation, 0), f(n.rotation, 1), f(n.rotation, 2));
        if (glm::length(q) > 1e-6f) r = glm::mat4_cast(glm::normalize(q));
    }
    if (n.scale.size() == 3) for (int i = 0; i < 3; ++i) s[i][i] = f(n.scale, static_cast<size_t>(i));
    return t * r * s;
}

// The rotation and position of a matrix that may also scale, shear or mirror.
core::Rigid RigidPart(const glm::mat4& m) {
    core::Rigid r;
    r.pos = FromGlm(glm::vec3(m[3]));
    glm::vec3 x(m[0]), y(m[1]);
    if (glm::length(x) < 1e-12f) return r;
    x = glm::normalize(x);
    y -= x * glm::dot(x, y);
    if (glm::length(y) < 1e-12f) return r;
    y = glm::normalize(y);
    const glm::vec3 z = glm::cross(x, y);
    for (int i = 0; i < 3; ++i) r.rot[static_cast<size_t>(i)] = {x[i], y[i], z[i]};
    return r;
}

float ToSrgb(float linear) { return std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f); }

class Loader {
public:
    Loader(const tinygltf::Model& src, GlbModel& out) : src_(src), out_(out), world_(src.nodes.size(), glm::mat4(1.0f)), seen_(src.nodes.size()) {}

    bool Run(std::string& err) {
        std::vector<int> roots;
        if (!src_.scenes.empty()) {
            const size_t s = src_.defaultScene >= 0 ? static_cast<size_t>(src_.defaultScene) : 0;
            if (s < src_.scenes.size()) roots = src_.scenes[s].nodes;
        } else {
            std::vector<bool> child(src_.nodes.size());
            for (const auto& n : src_.nodes) for (int c : n.children) if (Valid(c)) child[static_cast<size_t>(c)] = true;
            for (size_t i = 0; i < child.size(); ++i) if (!child[i]) roots.push_back(static_cast<int>(i));
        }
        // Parents first. An explicit stack, so a deep file cannot overflow the call stack.
        struct Item { int node; glm::mat4 parent; };
        std::vector<Item> stack;
        for (auto it = roots.rbegin(); it != roots.rend(); ++it) stack.push_back({*it, glm::mat4(1.0f)});
        std::vector<int> order;
        parent_.assign(src_.nodes.size(), -1);
        while (!stack.empty()) {
            const Item item = stack.back();
            stack.pop_back();
            if (!Valid(item.node) || seen_[static_cast<size_t>(item.node)]) continue;
            const auto i = static_cast<size_t>(item.node);
            seen_[i] = true;
            world_[i] = item.parent * LocalMatrix(src_.nodes[i]);
            order.push_back(item.node);
            const auto& kids = src_.nodes[i].children;
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
                if (Valid(*it) && !seen_[static_cast<size_t>(*it)]) {
                    parent_[static_cast<size_t>(*it)] = item.node;
                    stack.push_back({*it, world_[i]});
                }
            }
        }
        std::vector<int> slot(src_.nodes.size(), -1);
        for (int i : order) {
            GlbNode node;
            if (!Convert(i, node, err)) return false;
            if (node.primitives.empty()) continue;
            for (int p = parent_[static_cast<size_t>(i)]; p >= 0 && node.parent < 0; p = parent_[static_cast<size_t>(p)]) {
                node.parent = slot[static_cast<size_t>(p)];
            }
            slot[static_cast<size_t>(i)] = static_cast<int>(out_.nodes.size());
            out_.nodes.push_back(std::move(node));
        }
        return true;
    }

private:
    bool Valid(int node) const { return node >= 0 && static_cast<size_t>(node) < src_.nodes.size(); }

    bool Convert(int index, GlbNode& node, std::string& err) {
        const auto& n = src_.nodes[static_cast<size_t>(index)];
        if (n.mesh < 0 || static_cast<size_t>(n.mesh) >= src_.meshes.size()) return true;
        const auto& mesh = src_.meshes[static_cast<size_t>(n.mesh)];
        node.index = index;
        node.name = !n.name.empty() ? n.name : !mesh.name.empty() ? mesh.name : "Mesh_" + std::to_string(index);

        const glm::mat4 to_model = kFromGltf * world_[static_cast<size_t>(index)];
        node.pose = RigidPart(to_model * glm::transpose(kFromGltf));
        const glm::mat4 from_model = glm::inverse(ToGlm(node.pose));

        std::vector<glm::mat4> joints;
        if (n.skin >= 0 && static_cast<size_t>(n.skin) < src_.skins.size()) {
            const auto& skin = src_.skins[static_cast<size_t>(n.skin)];
            Accessor ibm;
            const bool has_ibm = Read(src_, skin.inverseBindMatrices, 16, ibm) && ibm.count >= skin.joints.size();
            for (size_t j = 0; j < skin.joints.size(); ++j) {
                glm::mat4 bind(1.0f);
                if (has_ibm) std::memcpy(&bind, ibm.values.data() + j * 16, sizeof(bind));
                joints.push_back(Valid(skin.joints[j]) ? world_[static_cast<size_t>(skin.joints[j])] * bind : bind);
            }
        }

        for (const auto& prim : mesh.primitives) {
            const int mode = prim.mode < 0 ? TINYGLTF_MODE_TRIANGLES : prim.mode;
            if (mode < TINYGLTF_MODE_TRIANGLES || mode > TINYGLTF_MODE_TRIANGLE_FAN) continue;  // points and lines
            GlbPrimitive part;
            if (!ConvertPrimitive(prim, mode, to_model, from_model, joints, part)) {
                err = "Mesh \"" + node.name + "\" has invalid or unsupported geometry data";
                return false;
            }
            if (part.mesh.indices.empty()) continue;
            for (const auto& v : part.mesh.vertices) Grow(node, v.pos, node.primitives.empty() && &v == part.mesh.vertices.data());
            out_.triangles += part.mesh.indices.size() / 3;
            node.primitives.push_back(std::move(part));
        }
        return true;
    }

    void Grow(GlbNode& node, const glm::vec3& v, bool first_in_node) {
        const glm::vec3 w(ToGlm(node.pose) * glm::vec4(v, 1));
        node.lo = first_in_node ? v : glm::min(node.lo, v);
        node.hi = first_in_node ? v : glm::max(node.hi, v);
        out_.lo = any_ ? glm::min(out_.lo, w) : w;
        out_.hi = any_ ? glm::max(out_.hi, w) : w;
        any_ = true;
    }

    bool ConvertPrimitive(const tinygltf::Primitive& prim, int mode, const glm::mat4& to_model, const glm::mat4& from_model,
                          const std::vector<glm::mat4>& joints, GlbPrimitive& out) {
        const auto attr = [&](const char* name) {
            const auto it = prim.attributes.find(name);
            return it == prim.attributes.end() ? -1 : it->second;
        };
        Accessor pos, nrm, uv, col, jnt, wgt;
        if (!Read(src_, attr("POSITION"), 3, pos)) return false;
        const auto optional = [&](const char* name, int comps, Accessor& a) {
            return attr(name) >= 0 && Read(src_, attr(name), comps, a) && a.count >= pos.count;
        };
        const bool has_nrm = optional("NORMAL", 3, nrm), has_col = optional("COLOR_0", 3, col);
        const bool skinned = !joints.empty() && optional("JOINTS_0", 4, jnt) && optional("WEIGHTS_0", 4, wgt);

        ReadMaterial(prim.material, out);
        int uv_set = 0;
        if (prim.material >= 0 && static_cast<size_t>(prim.material) < src_.materials.size()) {
            uv_set = src_.materials[static_cast<size_t>(prim.material)].pbrMetallicRoughness.baseColorTexture.texCoord;
        }
        const bool has_uv = optional(uv_set == 1 ? "TEXCOORD_1" : "TEXCOORD_0", 2, uv);
        if (!has_uv) out.image = -1;

        out.mesh.vertices.resize(pos.count);
        const glm::mat4 rigid_from_node = from_model * to_model;
        for (size_t i = 0; i < pos.count; ++i) {
            glm::mat4 m = rigid_from_node;
            if (skinned) {
                glm::mat4 blend(0.0f);
                float total = 0;
                for (size_t k = 0; k < 4; ++k) {
                    const auto j = static_cast<size_t>(jnt.values[i * 4 + k]);
                    const float w = wgt.values[i * 4 + k];
                    if (j < joints.size() && w > 0) {
                        blend += joints[j] * w;
                        total += w;
                    }
                }
                if (total > 0) m = from_model * kFromGltf * (blend * (1.0f / total));
            }
            Vertex& v = out.mesh.vertices[i];
            v.pos = glm::vec3(m * glm::vec4(pos.Vec3At(i), 1));
            if (has_nrm) {
                const glm::vec3 n = glm::transpose(glm::inverse(glm::mat3(m))) * nrm.Vec3At(i);
                v.normal = glm::length(n) > 1e-12f ? glm::normalize(n) : glm::vec3(0, 0, 1);
                if (!std::isfinite(v.normal.x + v.normal.y + v.normal.z)) v.normal = {0, 0, 1};
            }
            if (has_uv) v.uv = {uv.values[i * static_cast<size_t>(uv.comps)], uv.values[i * static_cast<size_t>(uv.comps) + 1]};
            if (has_col) {
                const glm::vec3 c = col.Vec3At(i);
                v.rgba = PackColor({ToSrgb(c.r), ToSrgb(c.g), ToSrgb(c.b)});
            }
        }

        std::vector<uint32_t> idx;
        if (prim.indices >= 0) {
            if (!ReadIndices(src_, prim.indices, idx)) return false;
            if (std::any_of(idx.begin(), idx.end(), [&](uint32_t i) { return i >= pos.count; })) return false;
        } else {
            idx.resize(pos.count);
            for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<uint32_t>(i);
        }
        auto& tri = out.mesh.indices;
        if (mode == TINYGLTF_MODE_TRIANGLES) {
            idx.resize(idx.size() / 3 * 3);
            tri = std::move(idx);
        } else {
            for (size_t i = 2; i < idx.size(); ++i) {
                if (mode == TINYGLTF_MODE_TRIANGLE_FAN) tri.insert(tri.end(), {idx[0], idx[i - 1], idx[i]});
                else if (i % 2 == 0) tri.insert(tri.end(), {idx[i - 2], idx[i - 1], idx[i]});
                else tri.insert(tri.end(), {idx[i - 1], idx[i - 2], idx[i]});
            }
        }

        if (!has_nrm) {  // glTF asks for flat shading, which needs unshared vertices
            std::vector<Vertex> flat;
            flat.reserve(tri.size());
            for (size_t i = 0; i + 2 < tri.size(); i += 3) {
                Vertex v[3] = {out.mesh.vertices[tri[i]], out.mesh.vertices[tri[i + 1]], out.mesh.vertices[tri[i + 2]]};
                const glm::vec3 n = glm::cross(v[1].pos - v[0].pos, v[2].pos - v[0].pos);
                for (Vertex& c : v) {
                    c.normal = glm::length(n) > 0 ? glm::normalize(n) : glm::vec3(0, 0, 1);
                    flat.push_back(c);
                }
            }
            for (size_t i = 0; i < tri.size(); ++i) tri[i] = static_cast<uint32_t>(i);
            out.mesh.vertices = std::move(flat);
        }
        return true;
    }

    void ReadMaterial(int index, GlbPrimitive& out) {
        if (index < 0 || static_cast<size_t>(index) >= src_.materials.size()) return;
        const auto& mat = src_.materials[static_cast<size_t>(index)];
        const auto& pbr = mat.pbrMetallicRoughness;
        if (mat.extras.IsObject() && mat.extras.Has("missing")) out_.missing_textures = true;  // from ConvertObj
        if (pbr.baseColorFactor.size() == 4) {
            for (int i = 0; i < 3; ++i) out.color[i] = ToSrgb(static_cast<float>(pbr.baseColorFactor[static_cast<size_t>(i)]));
        }
        if (mat.alphaMode != "OPAQUE") out.alpha_cutoff = mat.alphaMode == "MASK" ? static_cast<float>(mat.alphaCutoff) : 0.05f;
        const int t = pbr.baseColorTexture.index;
        if (t < 0) return;
        const int image = static_cast<size_t>(t) < src_.textures.size() ? src_.textures[static_cast<size_t>(t)].source : -1;
        if (image >= 0 && static_cast<size_t>(image) < out_.images.size() && !out_.images[static_cast<size_t>(image)].rgba.empty()) {
            out.image = image;
        } else {
            out_.missing_textures = true;
        }
    }

    const tinygltf::Model& src_;
    GlbModel& out_;
    std::vector<glm::mat4> world_;
    std::vector<bool> seen_;
    std::vector<int> parent_;
    bool any_ = false;
};

// Each new pixel is the average of those it covers.
std::vector<uint8_t> Smaller(const stbi_uc* px, int w, int h, int nw, int nh) {
    const auto at = [](int i, int from, int to) { return static_cast<size_t>(static_cast<int64_t>(i) * from / to); };
    std::vector<uint8_t> out(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
    uint8_t* to = out.data();
    for (int y = 0; y < nh; ++y) {
        const size_t y0 = at(y, h, nh), y1 = std::max(y0 + 1, at(y + 1, h, nh));
        for (int x = 0; x < nw; ++x) {
            const size_t x0 = at(x, w, nw), x1 = std::max(x0 + 1, at(x + 1, w, nw));
            uint32_t sum[4] = {};
            for (size_t sy = y0; sy < y1; ++sy) {
                for (size_t sx = x0; sx < x1; ++sx) for (size_t c = 0; c < 4; ++c) sum[c] += px[(sy * static_cast<size_t>(w) + sx) * 4 + c];
            }
            for (const uint32_t v : sum) *to++ = static_cast<uint8_t>(v / ((y1 - y0) * (x1 - x0)));
        }
    }
    return out;
}

// Reads the pictures of one model.
struct Images {
    uint64_t memory = 0, used = 0;  // of all pictures so far; 0 = no limit
    size_t smaller = 0;
    std::string error;  // only when the memory is not enough

    // An unreadable texture leaves the image empty instead of failing the whole model.
    void Decode(tinygltf::Image* image, const unsigned char* bytes, int size) {
        int w = 0, h = 0, comps = 0;
        if (!error.empty() || !stbi_info_from_memory(bytes, size, &w, &h, &comps) || w <= 0 || h <= 0 || w > kMaxImageSide || h > kMaxImageSide) return;
        const uint64_t whole = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4;
        if (!FitsInMemory(used + whole, memory, error)) return;
        stbi_uc* px = stbi_load_from_memory(bytes, size, &w, &h, &comps, 4);
        if (!px) return;
        const int side = std::max(w, h);
        image->width = w;
        image->height = h;
        if (side > kMaxShownImage) {
            const auto fit = [&](int n) { return std::max(1, static_cast<int>(static_cast<int64_t>(n) * kMaxShownImage / side)); };
            image->width = fit(w);
            image->height = fit(h);
            image->image = Smaller(px, w, h, image->width, image->height);
            ++smaller;
        } else {
            image->image.assign(px, px + whole);
        }
        used += image->image.size();
        stbi_image_free(px);
    }
};

bool OnImage(tinygltf::Image* image, const int, std::string*, std::string*, int, int, const unsigned char* bytes, int size, void* images) {
    // tinygltf does not check that an embedded image lies inside its buffer, so those wait for DecodeEmbedded.
    if (image->bufferView < 0) static_cast<Images*>(images)->Decode(image, bytes, size);
    return true;
}

void DecodeEmbedded(const tinygltf::Model& m, tinygltf::Image& image, Images& images) {
    if (image.bufferView < 0 || static_cast<size_t>(image.bufferView) >= m.bufferViews.size()) return;
    const auto& view = m.bufferViews[static_cast<size_t>(image.bufferView)];
    if (view.buffer < 0 || static_cast<size_t>(view.buffer) >= m.buffers.size()) return;
    const auto& data = m.buffers[static_cast<size_t>(view.buffer)].data;
    if (view.byteOffset >= data.size() || view.byteLength > data.size() - view.byteOffset ||
        view.byteLength > static_cast<size_t>(std::numeric_limits<int>::max())) return;
    images.Decode(&image, data.data() + view.byteOffset, static_cast<int>(view.byteLength));
}

}  // namespace

const GlbNode* GlbModel::FindNode(int index) const {
    const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const GlbNode& n) { return n.index == index; });
    return it == nodes.end() ? nullptr : &*it;
}

static bool HasExtension(const std::filesystem::path& file, const char* want) {
    std::string ext = file.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == want;
}

bool IsGlbFile(const std::filesystem::path& file) { return HasExtension(file, ".glb"); }
bool IsStlFile(const std::filesystem::path& file) { return HasExtension(file, ".stl"); }

bool FitsInMemory(uint64_t needed, uint64_t memory, std::string& out_error) {
    if (!memory || needed <= memory) return true;
    out_error = core::Say("model.refused.memory", {{"needed", core::MemoryText(needed)}, {"free", core::MemoryText(memory)}});
    return false;
}

static bool ReadModelFile(const std::filesystem::path& file, std::vector<unsigned char>& bytes, uint64_t memory, std::string& out_error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size == 0) {
        out_error = "Could not read " + file.filename().string();
        return false;
    }
    if (size > kMaxFileBytes) {
        out_error = "Model is larger than 1 GB";
        return false;
    }
    if (!FitsInMemory(MemoryToRead(size), memory, out_error)) return false;
    bytes.resize(static_cast<size_t>(size));
    std::ifstream in(file, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        out_error = "Could not read " + file.filename().string();
        return false;
    }
    return true;
}

bool LoadModel(const std::filesystem::path& file, GlbModel& out, std::string& out_error, uint64_t memory) {
    if (!IsStlFile(file)) return LoadGlb(file, out, out_error, memory);
    std::vector<unsigned char> bytes;
    if (!ReadModelFile(file, bytes, memory, out_error) ||
        !ParseStl({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, file.stem().string(), out, out_error)) return false;
    out.file_bytes = bytes.size();
    return true;
}

bool LoadGlb(const std::filesystem::path& file, GlbModel& out, std::string& out_error, uint64_t memory) {
    std::vector<unsigned char> bytes;
    if (!ReadModelFile(file, bytes, memory, out_error)) return false;
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "glTF", 4) != 0) {
        out_error = "Not a .glb file. Export your model as binary glTF (.glb)";
        return false;
    }

    tinygltf::TinyGLTF loader;
    Images images{.memory = memory, .used = MemoryToRead(bytes.size())};
    loader.SetImageLoader(OnImage, &images);
    tinygltf::FsCallbacks no_files{};
    no_files.FileExists = [](const std::string&, void*) { return false; };
    no_files.ExpandFilePath = [](const std::string& p, void*) { return p; };
    no_files.ReadWholeFile = [](std::vector<unsigned char>*, std::string*, const std::string&, void*) { return false; };
    no_files.WriteWholeFile = [](std::string*, const std::string&, const std::vector<unsigned char>&, void*) { return false; };
    no_files.GetFileSizeInBytes = [](size_t*, std::string*, const std::string&, void*) { return false; };
    loader.SetFsCallbacks(no_files);

    GlbModel model;
    try {
        tinygltf::Model src;
        std::string err, warn;
        if (!loader.LoadBinaryFromMemory(&src, &err, &warn, bytes.data(), static_cast<unsigned int>(bytes.size()))) {
            out_error = "Could not read model: " + (err.empty() ? "damaged file" : err.substr(0, 200));
            return false;
        }
        for (const auto& ext : src.extensionsRequired) {
            if (ext.find("draco") != std::string::npos || ext.find("meshopt") != std::string::npos) {
                out_error = "Model uses mesh compression (" + ext + "). Export it again without compression";
                return false;
            }
        }
        for (auto& image : src.images) {
            DecodeEmbedded(src, image, images);
            model.images.push_back({image.width, image.height, std::move(image.image)});
            if (model.images.back().rgba.size() != static_cast<size_t>(std::max(image.width, 0)) * static_cast<size_t>(std::max(image.height, 0)) * 4) {
                model.images.back() = {};
            }
        }
        if (!images.error.empty()) {
            out_error = images.error;
            return false;
        }
        model.smaller_images = images.smaller;
        model.file_bytes = bytes.size();
        if (!Loader(src, model).Run(out_error)) return false;
    } catch (const std::exception& ex) {
        out_error = std::string("Could not read model: ") + ex.what();
        return false;
    }
    if (model.triangles == 0) {
        out_error = "Model contains no triangles";
        return false;
    }
    out = std::move(model);
    return true;
}

float RaycastModel(const GlbModel& model, int node, const glm::mat4& to_local, const Ray& ray, glm::vec3* normal) {
    float best = -1;
    for (const auto& n : model.nodes) {
        if (node >= 0 && n.index != node) continue;
        const glm::mat4 m = node >= 0 ? to_local : glm::inverse(ToGlm(n.pose)) * to_local;
        const glm::vec3 o(m * glm::vec4(ray.origin, 1)), d(m * glm::vec4(ray.dir, 0));
        for (const auto& prim : n.primitives) {
            const auto& idx = prim.mesh.indices;
            for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                const glm::vec3& a = prim.mesh.vertices[idx[i]].pos;
                const glm::vec3 e1 = prim.mesh.vertices[idx[i + 1]].pos - a, e2 = prim.mesh.vertices[idx[i + 2]].pos - a;
                const glm::vec3 h = glm::cross(d, e2);
                const float det = glm::dot(e1, h);
                if (det == 0) continue;
                const glm::vec3 s = o - a;
                const float u = glm::dot(s, h) / det;
                const glm::vec3 q = glm::cross(s, e1);
                const float v = glm::dot(d, q) / det, t = glm::dot(e2, q) / det;
                if (u < 0 || v < 0 || u + v > 1 || t < 0 || (best >= 0 && t >= best)) continue;
                best = t;
                if (normal) *normal = glm::transpose(glm::mat3(m)) * glm::cross(e1, e2);
            }
        }
    }
    return best;
}

std::shared_ptr<const GlbModel> ModelCache::Get(const std::string& project_dir, const std::string& relpath) {
    if (const auto it = models_.find(relpath); it != models_.end()) return it->second;
    auto model = std::make_shared<GlbModel>();
    std::string err;
    const bool ok = IsSafeRelativePath(relpath) && LoadModel(std::filesystem::path(project_dir) / relpath, *model, err);
    return models_[relpath] = ok ? std::shared_ptr<const GlbModel>(std::move(model)) : nullptr;
}

}  // namespace boron::studio
