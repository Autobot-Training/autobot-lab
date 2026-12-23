cmake_minimum_required(VERSION 3.24)

project(autobot_lab
    VERSION 0.1.0
    DESCRIPTION "Motor-Agnostic Robotics & Neural Network Training Studio"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
include(CTest)

# Platform detection
if(APPLE)
    enable_language(OBJC OBJCXX)
    set(AUTOBOT_PLATFORM_NAME "macOS")
    add_compile_definitions(AUTOBOT_PLATFORM_MACOS=1)
elseif(WIN32)
    set(AUTOBOT_PLATFORM_NAME "Windows")
    add_compile_definitions(AUTOBOT_PLATFORM_WINDOWS=1 NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(UNIX)
    set(AUTOBOT_PLATFORM_NAME "Linux")
    add_compile_definitions(AUTOBOT_PLATFORM_LINUX=1)
else()
    set(AUTOBOT_PLATFORM_NAME "Unknown")
endif()

message(STATUS "Autobot Lab v${PROJECT_VERSION} configuring for ${AUTOBOT_PLATFORM_NAME} (${CMAKE_SYSTEM_PROCESSOR})")

# ------------------------------------------------------------------------------
# Dependency 1: nlohmann/json (Header-only JSON for core & studio serialization)
# ------------------------------------------------------------------------------
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")

FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# ------------------------------------------------------------------------------
# Dependency 2: SDL3 (Static build — Metal on macOS, Vulkan on Linux/Windows)
# ------------------------------------------------------------------------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.8/SDL3-3.2.8.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(SDL3)

# ------------------------------------------------------------------------------
# Dependency 3: Dear ImGui (docking branch — split into pure CPU core & SDL_GPU backend)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9b-docking.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_core STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
)

target_include_directories(imgui_core
    PUBLIC
        ${imgui_SOURCE_DIR}
)

add_library(imgui_sdl3_gpu STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp
)

target_include_directories(imgui_sdl3_gpu
    PUBLIC
        ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(imgui_sdl3_gpu
    PUBLIC
        imgui_core
        SDL3::SDL3-static
)

# ------------------------------------------------------------------------------
# Dependency 4: miniz (.alab packages)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    miniz
    URL https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(miniz)
add_library(miniz_lib STATIC ${miniz_SOURCE_DIR}/miniz.c)
target_include_directories(miniz_lib SYSTEM PUBLIC ${miniz_SOURCE_DIR})

# ------------------------------------------------------------------------------
# Dependency 5: GLM (3D view math)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    glm
    URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(glm)

# ------------------------------------------------------------------------------
# Dependency 6: tinygltf (.glb models) and ImGuizmo (move/rotate/scale handles)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    tinygltf
    URL https://github.com/syoyo/tinygltf/archive/refs/tags/v2.9.7.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none  # headers only; skip its own CMake targets
)
FetchContent_Declare(
    imguizmo
    URL https://github.com/CedricGuillemet/ImGuizmo/archive/5b473bc30438dc128520b90b688745bca85c4a91.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(tinygltf imguizmo)
add_library(tinygltf_headers INTERFACE)
target_include_directories(tinygltf_headers SYSTEM INTERFACE ${tinygltf_SOURCE_DIR})
add_library(imguizmo_lib STATIC ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp)
target_include_directories(imguizmo_lib SYSTEM PUBLIC ${imguizmo_SOURCE_DIR}/src)
target_link_libraries(imguizmo_lib PUBLIC imgui_core)

# ------------------------------------------------------------------------------
# Dependency 7: NanoSVG (reads the Tabler icons in assets/icons)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    nanosvg
    URL https://github.com/memononen/nanosvg/archive/239e102ec2c691f2902e20ace2ed36ee4a35cfe6.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(nanosvg)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/nanosvg_impl.c @ONLY CONTENT
    "#include <stdio.h>\n#include <string.h>\n#include <math.h>\n#define NANOSVG_IMPLEMENTATION\n#include <nanosvg.h>\n#define NANOSVGRAST_IMPLEMENTATION\n#include <nanosvgrast.h>\n")
add_library(nanosvg_lib STATIC ${CMAKE_CURRENT_BINARY_DIR}/nanosvg_impl.c)
target_include_directories(nanosvg_lib SYSTEM PUBLIC ${nanosvg_SOURCE_DIR}/src)

# The icons are built into the program, so there are no files to ship or find at run time.
file(GLOB AUTOBOT_ICONS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/*.svg)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${AUTOBOT_ICONS})
set(icon_data "#pragma once\n#include <string_view>\nstruct IconFile { std::string_view name, svg; };\ninline constexpr IconFile kIconFiles[] = {\n")
foreach(icon ${AUTOBOT_ICONS})
    get_filename_component(icon_name ${icon} NAME_WE)
    file(READ ${icon} icon_svg)
    string(APPEND icon_data "{\"${icon_name}\", R\"svg(${icon_svg})svg\"},\n")
endforeach()
string(APPEND icon_data "};\n")
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/icon_data.h CONTENT "${icon_data}" @ONLY)

# ------------------------------------------------------------------------------
# Dependency 8: imgui-node-editor (NN Blueprint canvas). 0.10.0 before its release: 0.9.x opens
# dropdowns in the wrong place and cannot set the zoom.
# ------------------------------------------------------------------------------
FetchContent_Declare(
    imgui_node_editor
    URL https://github.com/thedmd/imgui-node-editor/archive/27bcacec350a37db43e3afb8d37223237912577c.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(imgui_node_editor)
add_library(node_editor_lib STATIC
    ${imgui_node_editor_SOURCE_DIR}/crude_json.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_canvas.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_node_editor.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_node_editor_api.cpp
)
target_include_directories(node_editor_lib SYSTEM PUBLIC ${imgui_node_editor_SOURCE_DIR})
target_link_libraries(node_editor_lib PUBLIC imgui_core)

# ------------------------------------------------------------------------------
# Target 1: autobot_core (Pure C++20 — ZERO SDL3, Metal, Vulkan, or ImGui deps)
# ------------------------------------------------------------------------------
add_library(autobot_core STATIC
    core/core_version.cpp
    core/scene_json.cpp
    core/scene_ops.cpp
    core/graph.cpp
)

target_include_directories(autobot_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(autobot_core
    PUBLIC
        nlohmann_json::nlohmann_json
)

if(MSVC)
    target_compile_options(autobot_core PRIVATE /W4)
else()
    target_compile_options(autobot_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Target 2: studio_ui (Design Tokens, Typography & Reusable Component Library)
# Pure Dear ImGui — compiles & tests headlessly with zero GPU/Window dependency
# ------------------------------------------------------------------------------
add_library(studio_ui STATIC
    studio/ui/theme.cpp
    studio/ui/typography.cpp
    studio/ui/icons.cpp
    studio/ui/components.cpp
)

target_include_directories(studio_ui
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_include_directories(studio_ui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

target_link_libraries(studio_ui
    PUBLIC
        imgui_core
    PRIVATE
        nanosvg_lib
)

if(MSVC)
    target_compile_options(studio_ui PRIVATE /W4)
else()
    target_compile_options(studio_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Target 3: autobot_studio (Native Desktop Studio Executable)
# ------------------------------------------------------------------------------
add_executable(autobot_studio
    studio/main.cpp
    studio/app_config.cpp
    studio/serializer.cpp
    studio/package.cpp
    studio/panels/welcome_panel.cpp
    studio/panels/export_panel.cpp
    studio/panels/scene_panels.cpp
    studio/panels/blueprint_panel.cpp
    studio/panels/content_browser.cpp
    studio/file_dialogs.cpp
    studio/editor.cpp
    studio/workspace.cpp
    studio/glb_model.cpp
    studio/stl_model.cpp
    studio/model_convert.cpp
    studio/model_import.cpp
    studio/panels/model_panel.cpp
    studio/view/mesh.cpp
    studio/view/renderer.cpp
    studio/view/viewport.cpp
)

target_include_directories(autobot_studio
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(autobot_studio
    PRIVATE
        autobot_core
        studio_ui
        miniz_lib
        glm::glm
        tinygltf_headers
        imguizmo_lib
        node_editor_lib
        imgui_sdl3_gpu
)

if(MSVC)
    target_compile_options(autobot_studio PRIVATE /W4)
else()
    target_compile_options(autobot_studio PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Target 4: autobot_tests (C++20 doctest Unit + Headless UI Component Suite)
# ------------------------------------------------------------------------------
if(BUILD_TESTING)
    FetchContent_Declare(
        doctest
        URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(doctest)

    add_executable(autobot_tests
        tests/test_main.cpp
        tests/test_tokens.cpp
        tests/test_ui_components.cpp
        tests/test_core_serializer.cpp
        tests/test_scene_package.cpp
        tests/test_welcome_panel.cpp
        tests/test_workspace.cpp
        tests/test_scene_ops.cpp
        tests/test_graph.cpp
        tests/test_view.cpp
        tests/test_models.cpp
        tests/test_content_browser.cpp
        studio/app_config.cpp
        studio/serializer.cpp
        studio/package.cpp
        studio/panels/welcome_panel.cpp
        studio/panels/export_panel.cpp
        studio/panels/scene_panels.cpp
        studio/panels/blueprint_panel.cpp
        studio/panels/content_browser.cpp
        studio/file_dialogs.cpp
        studio/editor.cpp
        studio/workspace.cpp
        studio/glb_model.cpp
        studio/stl_model.cpp
        studio/model_convert.cpp
        studio/model_import.cpp
        studio/panels/model_panel.cpp
        studio/view/mesh.cpp
        studio/view/renderer.cpp
        studio/view/viewport.cpp
    )

    target_include_directories(autobot_tests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
    )

    target_link_libraries(autobot_tests
        PRIVATE
            autobot_core
            studio_ui
            miniz_lib
            glm::glm
            tinygltf_headers
            imguizmo_lib
            node_editor_lib
            SDL3::SDL3-static
            doctest::doctest
    )

    if(MSVC)
        target_compile_options(autobot_tests PRIVATE /W4)
    else()
        target_compile_options(autobot_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME autobot_unit_and_ui_tests COMMAND autobot_tests)
endif()
