cmake_minimum_required(VERSION 3.28)
project(onora-engine VERSION 0.1.0 LANGUAGES CXX)

set(ONORA_VERSION_SUFFIX "-versionless")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.4
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(
    vulkan-headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG        v1.4.313
)
FetchContent_MakeAvailable(vulkan-headers)

FetchContent_Declare(
    volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG        vulkan-sdk-1.4.313.0
)
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(volk)
target_include_directories(volk PUBLIC "${vulkan-headers_SOURCE_DIR}/include")
target_include_directories(volk_headers INTERFACE "${vulkan-headers_SOURCE_DIR}/include")

FetchContent_Declare(
    vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.4.0
)
set(VMA_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(vma)

add_executable(onora
    src/main.cpp
    src/input/input.cpp
    src/windowing/window.cpp
    src/renderer/renderer.cpp
)

target_include_directories(onora PRIVATE src)
target_compile_definitions(onora PRIVATE VERSION="${PROJECT_VERSION}${ONORA_VERSION_SUFFIX}" VK_NO_PROTOTYPES)
target_link_libraries(onora PRIVATE glfw volk volk_headers GPUOpen::VulkanMemoryAllocator)
