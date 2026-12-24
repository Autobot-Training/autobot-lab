#include "core/episode.h"

#include "core/file_io.h"

#include <bit>
#include <cmath>
#include <cstring>

namespace boron::core {
namespace {

static_assert(std::endian::native == std::endian::little, "episode files are little-endian");
constexpr uint32_t kMagic = 0x32504542;  // "BEP2"
constexpr uint32_t kMaxPerFrame = 100000;

struct Header {
    uint32_t magic = kMagic, robot = 0;
    uint64_t number = 0;
    uint32_t end = 0;
    float score = 0, frame_seconds = 0;
    uint32_t parts = 0, objects = 0, unused = 0;
};
static_assert(sizeof(Header) == 40);

}  // namespace

Rigid Episode::Pose(size_t frame, size_t item) const {
    const float* v = poses.data() + 7 * (frame * PerFrame() + item);
    return {MatFromQuat({v[3], v[4], v[5], v[6]}), {v[0], v[1], v[2]}};
}

void Episode::Add(const Rigid& pose) {
    const auto q = QuatFromMat(pose.rot);
    poses.insert(poses.end(), {pose.pos[0], pose.pos[1], pose.pos[2], q[0], q[1], q[2], q[3]});
}

bool SaveEpisode(const Episode& e, const std::filesystem::path& file, std::string& out_error) {
    const Header h{kMagic, e.robot, e.number, static_cast<uint32_t>(e.end), e.score, e.frame_seconds, e.parts,
                   static_cast<uint32_t>(e.objects.size()), 0};
    std::string bytes(sizeof(h) + 4 * (e.objects.size() + e.poses.size()), '\0');
    char* at = bytes.data();
    std::memcpy(at, &h, sizeof(h));
    if (!e.objects.empty()) std::memcpy(at + sizeof(h), e.objects.data(), 4 * e.objects.size());
    if (!e.poses.empty()) std::memcpy(at + sizeof(h) + 4 * e.objects.size(), e.poses.data(), 4 * e.poses.size());
    return ReplaceFile(file, bytes, out_error);
}

bool LoadEpisode(const std::filesystem::path& file, Episode& out, std::string& out_error) {
    std::string bytes;
    if (!ReadFile(file, bytes, out_error)) return false;
    Header h;
    const auto damaged = [&] {
        out_error = "The recording is damaged: " + file.string();
        return false;
    };
    if (bytes.size() < sizeof(h)) return damaged();
    std::memcpy(&h, bytes.data(), sizeof(h));
    const size_t rest = bytes.size() - sizeof(h);
    if (h.magic != kMagic || h.parts > kMaxPerFrame || h.objects > kMaxPerFrame || !(h.frame_seconds > 0) ||
        !std::isfinite(h.frame_seconds) || h.end > static_cast<uint32_t>(EpisodeEnd::Fell) || rest < 4 * size_t{h.objects}) return damaged();
    const size_t frame = 28 * (size_t{h.parts} + h.objects), data = rest - 4 * size_t{h.objects};
    if (frame == 0 || data == 0 || data % frame != 0) return damaged();
    Episode e;
    e.robot = h.robot;
    e.number = h.number;
    e.end = static_cast<EpisodeEnd>(h.end);
    e.score = h.score;
    e.frame_seconds = h.frame_seconds;
    e.parts = h.parts;
    e.objects.resize(h.objects);
    e.poses.resize(data / 4);
    if (h.objects) std::memcpy(e.objects.data(), bytes.data() + sizeof(h), 4 * size_t{h.objects});
    std::memcpy(e.poses.data(), bytes.data() + sizeof(h) + 4 * size_t{h.objects}, data);
    out = std::move(e);
    return true;
}

}  // namespace boron::core
