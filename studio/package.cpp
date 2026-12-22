#include "studio/package.h"

#include "core/scene_ops.h"
#include "studio/serializer.h"

#include <miniz.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

namespace autobot::studio {

namespace fs = std::filesystem;

namespace {

constexpr mz_uint64 kMaxUnpackedBytes = 4ull * 1024 * 1024 * 1024;
constexpr mz_uint kMaxEntries = 20000;

bool IsSafeEntryName(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos ||
        name.find(':') != std::string_view::npos) {
        return false;
    }
    for (const auto& piece : fs::path(name)) {
        if (piece == "..") {
            return false;
        }
    }
    return true;
}

struct Reader {
    mz_zip_archive zip{};
    bool open = false;
    ~Reader() {
        if (open) mz_zip_reader_end(&zip);
    }
};

bool Unpack(const fs::path& archive, const fs::path& dest, std::string& out_error) {
    Reader r;
    r.open = mz_zip_reader_init_file(&r.zip, archive.string().c_str(), 0);
    if (!r.open) {
        out_error = "Not a readable .alab archive: " + archive.string();
        return false;
    }

    const mz_uint count = mz_zip_reader_get_num_files(&r.zip);
    if (count > kMaxEntries) {
        out_error = "Archive has too many files";
        return false;
    }
    if (mz_zip_reader_locate_file(&r.zip, "project.json", nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE) < 0) {
        out_error = "Archive has no project.json: " + archive.filename().string();
        return false;
    }

    mz_uint64 total = 0;
    std::vector<mz_zip_archive_file_stat> stats(count);
    for (mz_uint i = 0; i < count; ++i) {
        if (!mz_zip_reader_file_stat(&r.zip, i, &stats[i]) || !IsSafeEntryName(stats[i].m_filename)) {
            out_error = "Archive contains an unsafe or unreadable entry";
            return false;
        }
        total += stats[i].m_uncomp_size;
        if (stats[i].m_uncomp_size > kMaxUnpackedBytes || total > kMaxUnpackedBytes) {
            out_error = "Archive is too large to unpack";
            return false;
        }
    }

    for (mz_uint i = 0; i < count; ++i) {
        const fs::path target = dest / fs::path(stats[i].m_filename);
        std::error_code ec;
        if (stats[i].m_is_directory) {
            fs::create_directories(target, ec);
            continue;
        }
        fs::create_directories(target.parent_path(), ec);
        if (ec || !mz_zip_reader_extract_to_file(&r.zip, i, target.string().c_str(), 0)) {
            out_error = std::string("Could not unpack ") + stats[i].m_filename;
            return false;
        }
    }
    return true;
}

fs::path UniqueChild(const fs::path& parent, const std::string& stem) {
    fs::path candidate = parent / stem;
    std::error_code ec;
    for (int n = 2; fs::exists(candidate, ec); ++n) {
        candidate = parent / (stem + "_" + std::to_string(n));
    }
    return candidate;
}

}  // namespace

bool ExportAlabPackage(const fs::path& project_dir, const fs::path& out_file, std::string& out_error) {
    std::error_code ec;
    if (!fs::exists(project_dir / "project.json", ec)) {
        out_error = "No project.json found in: " + project_dir.string();
        return false;
    }

    // Collect first, so an archive written inside the project folder is never added to itself.
    std::vector<fs::path> files;
    fs::recursive_directory_iterator it(project_dir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->is_symlink()) {
            continue;
        }
        const fs::path rel = it->path().lexically_relative(project_dir);
        if (it->is_directory()) {
            if (rel == "exports") it.disable_recursion_pending();
            continue;
        }
        const auto ext = rel.extension();
        if (it->is_regular_file() && ext != ".tmp" && ext != ".alab") {
            files.push_back(rel);
        }
    }
    if (ec) {
        out_error = "Could not read project folder: " + ec.message();
        return false;
    }

    const fs::path tmp = out_file.string() + ".tmp";
    fs::create_directories(out_file.parent_path(), ec);

    mz_zip_archive zip{};
    bool ok = mz_zip_writer_init_file(&zip, tmp.string().c_str(), 0);
    for (size_t i = 0; ok && i < files.size(); ++i) {
        ok = mz_zip_writer_add_file(
            &zip, files[i].generic_string().c_str(), (project_dir / files[i]).string().c_str(),
            nullptr, 0, MZ_DEFAULT_LEVEL);
    }
    ok = ok && mz_zip_writer_finalize_archive(&zip);
    if (!ok) {
        out_error = std::string("Could not write archive: ") + mz_zip_get_error_string(mz_zip_get_last_error(&zip));
    }
    ok = mz_zip_writer_end(&zip) && ok;

    if (ok) {
        fs::rename(tmp, out_file, ec);
        if (!ec) {
            return true;
        }
        out_error = "Could not write archive: " + ec.message();
    }
    fs::remove(tmp, ec);
    return false;
}

bool ImportAlabPackage(
    const fs::path& archive,
    const fs::path& dest_parent,
    core::ProjectData& out_project,
    std::string& out_error) {
    std::error_code ec;
    fs::create_directories(dest_parent, ec);
    std::string stem = SanitizeProjectFolderSlug(archive.stem().string());
    if (stem.empty()) {
        stem = "imported_project";
    }
    const fs::path dest = UniqueChild(dest_parent, stem);
    if (!fs::create_directory(dest, ec)) {
        out_error = "Could not create project folder: " + dest.string();
        return false;
    }
    if (Unpack(archive, dest, out_error) && LoadProjectFromDisk(dest, out_project, out_error)) {
        return true;
    }
    fs::remove_all(dest, ec);  // only ever the folder created above
    return false;
}

namespace {

bool SameContent(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(fa), {}, std::istreambuf_iterator<char>(fb));
}

// Copies a mesh the source project references and points `relpath` at the copy. A different file
// with the same name is kept, and the new one gets a suffix.
bool CopyAsset(const fs::path& source_dir, const fs::path& dest_dir, std::string& relpath, std::string& out_error) {
    if (relpath.empty()) return true;
    if (!IsSafeEntryName(relpath)) {
        out_error = "Refusing mesh path outside the source project: " + relpath;
        return false;
    }
    const fs::path from = source_dir / relpath;
    std::error_code ec;
    if (!fs::is_regular_file(from, ec)) {
        out_error = "Mesh missing in the source project: " + relpath;
        return false;
    }
    fs::create_directories(dest_dir / "assets", ec);
    const fs::path name = from.filename();
    fs::path to = dest_dir / "assets" / name;
    for (int n = 2; fs::exists(to, ec) && !SameContent(from, to); ++n) {
        to = dest_dir / "assets" / (name.stem().string() + "_" + std::to_string(n) + name.extension().string());
    }
    if (!fs::exists(to, ec) && !fs::copy_file(from, to, ec)) {
        out_error = "Could not copy " + relpath + ": " + ec.message();
        return false;
    }
    relpath = "assets/" + to.filename().string();
    return true;
}

bool LoadOther(const fs::path& source_dir, const core::ProjectData& project, core::ProjectData& src, std::string& out_error) {
    if (!LoadProjectFromDisk(source_dir, src, out_error)) return false;
    std::error_code ec;
    if (fs::equivalent(src.project_dir, project.project_dir, ec)) {
        out_error = "That is the project you have open";
        return false;
    }
    return true;
}

}  // namespace

bool ImportEnvironmentFrom(const fs::path& source_dir, core::ProjectData& project, std::string& out_error) {
    core::ProjectData src;
    if (!LoadOther(source_dir, project, src, out_error)) return false;
    for (auto& o : src.obstacles) {
        if (!CopyAsset(src.project_dir, project.project_dir, o.glb_relpath, out_error)) return false;
    }
    project.terrain_width = src.terrain_width;
    project.terrain_height = src.terrain_height;
    project.terrain_cell_size = src.terrain_cell_size;
    project.terrain_heights = std::move(src.terrain_heights);
    // Remove first, so blueprint nodes reading the old triggers go with them.
    while (!project.triggers.empty()) core::RemoveEntity(project, std::string(project.triggers.front().id));
    project.triggers = std::move(src.triggers);
    project.obstacles = std::move(src.obstacles);
    project.sim.gravity = src.sim.gravity;
    project.sim.base_wind = src.sim.base_wind;
    project.sim.wind_gust_amplitude = src.sim.wind_gust_amplitude;
    project.sim.ambient_temp_celsius = src.sim.ambient_temp_celsius;
    return true;
}

bool ImportRobotRigFrom(const fs::path& source_dir, core::ProjectData& project, std::string& out_error) {
    core::ProjectData src;
    if (!LoadOther(source_dir, project, src, out_error)) return false;
    for (auto& part : src.parts) {
        if (!CopyAsset(src.project_dir, project.project_dir, part.glb_relpath, out_error)) return false;
    }
    const auto clear = [&](auto& items) {
        while (!items.empty()) core::RemoveEntity(project, std::string(items.front().id));
    };
    clear(project.parts);
    clear(project.engines);
    clear(project.sensors);
    project.robot_name = src.robot_name;
    project.parts = std::move(src.parts);
    project.engines = std::move(src.engines);
    project.sensors = std::move(src.sensors);
    return true;
}

}  // namespace autobot::studio
