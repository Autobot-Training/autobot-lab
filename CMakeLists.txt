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

# Platform detection
if(APPLE)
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
# Target 1: autobot_core (Pure C++20 — ZERO SDL3, Metal, Vulkan, or ImGui deps)
# ------------------------------------------------------------------------------
add_library(autobot_core STATIC
    core/core_version.cpp
)

target_include_directories(autobot_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(MSVC)
    target_compile_options(autobot_core PRIVATE /W4)
else()
    target_compile_options(autobot_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ------------------------------------------------------------------------------
# Target 2: autobot_studio (Native Desktop Studio Executable)
# ------------------------------------------------------------------------------
add_executable(autobot_studio
    studio/main.cpp
)

target_link_libraries(autobot_studio
    PRIVATE
        autobot_core
)

if(MSVC)
    target_compile_options(autobot_studio PRIVATE /W4)
else()
    target_compile_options(autobot_studio PRIVATE -Wall -Wextra -Wpedantic)
endif()
