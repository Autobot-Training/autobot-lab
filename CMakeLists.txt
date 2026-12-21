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
# Dependency: SDL3 (Static build — Metal on macOS, Vulkan on Linux/Windows)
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
        SDL3::SDL3-static
)

if(MSVC)
    target_compile_options(autobot_studio PRIVATE /W4)
else()
    target_compile_options(autobot_studio PRIVATE -Wall -Wextra -Wpedantic)
endif()
