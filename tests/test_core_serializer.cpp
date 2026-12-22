#include "core/scene_data.h"
#include "studio/serializer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>

TEST_CASE("Core BuildInfo and Project Serializer round-trip cleanly") {
    const auto info = autobot::core::GetBuildInfo();
    CHECK(!info.version.empty());
    CHECK(info.logical_cpu_cores >= 1u);
    CHECK(info.recommended_instances >= 1u);
    CHECK(info.recommended_instances <= info.logical_cpu_cores);

    CHECK(autobot::studio::SanitizeProjectFolderSlug("RC Plane Forest A-to-B!") == "RC_Plane_Forest_A-to-B");

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path temp_dir =
        std::filesystem::temp_directory_path() / ("autobot_unit_proj_" + std::to_string(stamp));

    autobot::core::ProjectData created;
    std::string err;
    REQUIRE_MESSAGE(
        autobot::studio::CreateNewProjectOnDisk(
            temp_dir,
            "RC Plane Forest A-to-B",
            autobot::core::ProjectTemplateKind::StarterRcPlane,
            8u,
            created,
            err),
        err);

    CHECK(std::filesystem::exists(temp_dir / "project.json"));
    CHECK(std::filesystem::exists(temp_dir / "terrain.bin"));
    CHECK(std::filesystem::is_directory(temp_dir / "assets"));
    CHECK(std::filesystem::is_directory(temp_dir / "checkpoints"));

    autobot::core::ProjectData loaded;
    REQUIRE_MESSAGE(autobot::studio::LoadProjectFromDisk(temp_dir, loaded, err), err);
    CHECK(loaded.name == "RC Plane Forest A-to-B");
    CHECK(loaded.sim.parallel_instances == 8u);
    CHECK(loaded.sim.physics_hz == 500u);
    CHECK(loaded.sim.brain_hz == 50u);
    CHECK(loaded.engines.size() == 4u);
    CHECK(loaded.sensors.size() == 2u);
    CHECK(loaded.terrain_heights.size() == 128u * 128u);

    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
}
