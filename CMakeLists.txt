cmake_minimum_required(VERSION 3.28)
project(onora-engine VERSION 0.1.0 LANGUAGES CXX)

set(ONORA_VERSION_SUFFIX "-versionless")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ONORA_USE_CCACHE "Use ccache if available" ON)
option(ONORA_USE_MOLD "Use mold linker if available" ON)

if(ONORA_USE_CCACHE)
    if(CMAKE_CXX_COMPILER_LAUNCHER MATCHES "ccache" OR CMAKE_C_COMPILER_LAUNCHER MATCHES "ccache")
        message(STATUS "ccache: enabled (via launcher: ${CMAKE_CXX_COMPILER_LAUNCHER})")
    else()
        find_program(CCACHE_PROGRAM ccache)
        if(CCACHE_PROGRAM)
            set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}" CACHE STRING "" FORCE)
            set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}" CACHE STRING "" FORCE)
            message(STATUS "ccache: enabled (${CCACHE_PROGRAM})")
        else()
            message(STATUS "ccache: not found - disabled")
        endif()
    endif()
endif()

if(ONORA_USE_MOLD)
    if(CMAKE_EXE_LINKER_FLAGS MATCHES "mold" OR CMAKE_SHARED_LINKER_FLAGS MATCHES "mold")
        message(STATUS "mold: enabled (via linker flags: ${CMAKE_EXE_LINKER_FLAGS})")
    else()
        find_program(MOLD_PROGRAM mold)
        if(MOLD_PROGRAM)
            include(CheckLinkerFlag)
            check_linker_flag(CXX "-fuse-ld=mold" HAS_MOLD)
            if(HAS_MOLD)
                add_link_options("-fuse-ld=mold")
                message(STATUS "mold: enabled (${MOLD_PROGRAM} -fuse-ld=mold)")
            else()
                message(STATUS "mold: found at ${MOLD_PROGRAM} but -fuse-ld=mold not supported")
            endif()
        else()
            message(STATUS "mold: not found - disabled")
        endif()
    endif()
endif()

find_package(Threads REQUIRED)

find_program(SLANGC slangc REQUIRED)
find_program(GLSLC glslc)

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
target_include_directories(volk SYSTEM PUBLIC "${vulkan-headers_SOURCE_DIR}/include")
target_include_directories(volk_headers SYSTEM INTERFACE "${vulkan-headers_SOURCE_DIR}/include")

FetchContent_Declare(
    vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.4.0
)
set(VMA_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(vma)

FetchContent_Declare(
    cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG        v1.13
)
FetchContent_MakeAvailable(cgltf)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        master
)
FetchContent_MakeAvailable(stb)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(
    meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG        v0.22
)
FetchContent_MakeAvailable(meshoptimizer)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.5
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(
    entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v3.15.0
)
FetchContent_MakeAvailable(entt)

FetchContent_Declare(
    glaze
    GIT_REPOSITORY https://github.com/stephenberry/glaze.git
    GIT_TAG        main
)
FetchContent_MakeAvailable(glaze)

FetchContent_Declare(
    jolt
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.1.0
)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(USE_AVX ON CACHE BOOL "" FORCE)
set(USE_AVX2 ON CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    if(MSVC)
        add_compile_options(/favor:AMD64)
    else()
        add_compile_options(-mavx2 -mfma -mbmi -mpopcnt -mlzcnt)
    endif()
endif()
FetchContent_GetProperties(jolt)
if(NOT jolt_POPULATED)
    FetchContent_Populate(jolt)
    add_subdirectory(${jolt_SOURCE_DIR}/Build ${jolt_BINARY_DIR} EXCLUDE_FROM_ALL)
    if(MSVC)
        target_compile_options(Jolt PRIVATE /wd4865)
    endif()
    string(REPLACE "-Werror" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    string(REPLACE "-Werror" "" CMAKE_C_FLAGS "${CMAKE_C_FLAGS}")
endif()

if(WIN32)
    FetchContent_Declare(
        fidelityfx
        GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK.git
        GIT_TAG        v1.1.4
    )
else()
    FetchContent_Declare(
        fidelityfx
        GIT_REPOSITORY https://github.com/DethRaid/FidelityFX-SDK-Linux.git
        GIT_TAG        linux
    )
endif()
FetchContent_GetProperties(fidelityfx)
if(NOT fidelityfx_POPULATED)
    FetchContent_Populate(fidelityfx)
endif()
set(FFX_GPU_PATH ${fidelityfx_SOURCE_DIR}/sdk/include/FidelityFX/gpu)
set(FFX_INCLUDE ${fidelityfx_SOURCE_DIR}/sdk/include)
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw volk_headers)
target_compile_definitions(imgui PUBLIC VK_NO_PROTOTYPES IMGUI_IMPL_VULKAN_NO_PROTOTYPES)

set(SHADER_DIR ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_OUT_DIR ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT_DIR})
file(MAKE_DIRECTORY ${SHADER_OUT_DIR}/ffx)

set(SHADER_DEFS
    mesh.slang vertex meshVertex mesh_vert
    mesh.slang fragment meshFragment mesh_frag
    shadow.slang vertex shadowVertex shadow_vert
    skybox.slang vertex skyboxVertex skybox_vert
    skybox.slang fragment skyboxFragment skybox_frag
    light_cull.slang compute cullLights light_cull
    equirect_to_cubemap.slang compute equiretToCubemap equirect_to_cubemap
    irradiance_convolution.slang compute irradianceConv irradiance_convolution
    prefilter_env.slang compute prefilterEnv prefilter_env
    brdf_lut.slang compute brdfLutGen brdf_lut
)

set(FFX_GLSL_SHADERS
    ffx_cas
    ffx_fsr_easu
    ffx_fsr_rcas
    ffx_lpm
)

set(SPV_OUTPUTS "")
list(LENGTH SHADER_DEFS SHADER_DEFS_LEN)

set(I 0)
while(I LESS SHADER_DEFS_LEN)
    list(GET SHADER_DEFS ${I}     SLANG_FILE)
    math(EXPR I "${I} + 1")
    list(GET SHADER_DEFS ${I}     STAGE)
    math(EXPR I "${I} + 1")
    list(GET SHADER_DEFS ${I}     ENTRY)
    math(EXPR I "${I} + 1")
    list(GET SHADER_DEFS ${I}     OUTPUT_NAME)
    math(EXPR I "${I} + 1")

    set(SPV_FILE ${SHADER_OUT_DIR}/${OUTPUT_NAME}.spv)

    add_custom_command(
        OUTPUT ${SPV_FILE}
        COMMAND ${SLANGC} -target spirv -stage ${STAGE} -entry ${ENTRY}
                -o ${SPV_FILE} ${SHADER_DIR}/${SLANG_FILE}
        DEPENDS ${SHADER_DIR}/${SLANG_FILE}
        COMMENT "Compiling ${SLANG_FILE} [${STAGE}:${ENTRY}] -> ${OUTPUT_NAME}.spv"
        VERBATIM
    )

    list(APPEND SPV_OUTPUTS ${SPV_FILE})
endwhile()

set(INDIRECT_DEFS
    mesh.slang vertex meshVertex mesh_vert_indirect
    shadow.slang vertex shadowVertex shadow_vert_indirect
)
list(LENGTH INDIRECT_DEFS INDIRECT_DEFS_LEN)
set(I 0)
while(I LESS INDIRECT_DEFS_LEN)
    list(GET INDIRECT_DEFS ${I}     SLANG_FILE)
    math(EXPR I "${I} + 1")
    list(GET INDIRECT_DEFS ${I}     STAGE)
    math(EXPR I "${I} + 1")
    list(GET INDIRECT_DEFS ${I}     ENTRY)
    math(EXPR I "${I} + 1")
    list(GET INDIRECT_DEFS ${I}     OUTPUT_NAME)
    math(EXPR I "${I} + 1")

    set(SPV_FILE ${SHADER_OUT_DIR}/${OUTPUT_NAME}.spv)

    add_custom_command(
        OUTPUT ${SPV_FILE}
        COMMAND ${SLANGC} -target spirv -stage ${STAGE} -entry ${ENTRY}
                -D USE_INDIRECT=1
                -o ${SPV_FILE} ${SHADER_DIR}/${SLANG_FILE}
        DEPENDS ${SHADER_DIR}/${SLANG_FILE}
        COMMENT "Compiling ${SLANG_FILE} [${STAGE}:${ENTRY}] -> ${OUTPUT_NAME}.spv (indirect)"
        VERBATIM
    )

    list(APPEND SPV_OUTPUTS ${SPV_FILE})
endwhile()

if(GLSLC)
    foreach(FFX_SHADER ${FFX_GLSL_SHADERS})
        set(GLSL_SRC ${CMAKE_SOURCE_DIR}/shaders/ffx/${FFX_SHADER}.glsl)
        set(GLSL_SPV ${SHADER_OUT_DIR}/ffx/${FFX_SHADER}.spv)
        add_custom_command(
            OUTPUT ${GLSL_SPV}
            COMMAND ${GLSLC} -I ${FFX_GPU_PATH} -DFFX_GPU=1 -DFFX_GLSL=1 --target-env=vulkan1.3 -fshader-stage=compute ${GLSL_SRC} -o ${GLSL_SPV}
            DEPENDS ${GLSL_SRC}
            COMMENT "Compiling FFX ${FFX_SHADER}.glsl -> ffx/${FFX_SHADER}.spv"
            VERBATIM
        )
        list(APPEND SPV_OUTPUTS ${GLSL_SPV})
    endforeach()
else()
    message(WARNING "glslc not found - FFX shaders will not be built. Install shaderc for FSR1/CAS/LPM support")
endif()

add_custom_target(shaders DEPENDS ${SPV_OUTPUTS})

add_library(onora_core STATIC
    src/core/application.cpp
    src/core/engine_cfg.cpp
    src/input/input.cpp
    src/input/keybinds.cpp
    src/windowing/window.cpp
    src/renderer/renderer.cpp
    src/renderer/vma_allocator.cpp
    src/renderer/descriptors.cpp
    src/renderer/buffer_manager.cpp
    src/renderer/texture_manager.cpp
    src/renderer/mesh_loader.cpp
    src/renderer/material_manager.cpp
    src/renderer/ibl.cpp
    src/renderer/postprocess.cpp
    src/scene/scene_manager.cpp
    src/scene/scene_file.cpp
    src/resources/gltf_loader.cpp
    src/resources/primitive_mesh.cpp
    src/physics/physics.cpp
)
target_include_directories(onora_core PUBLIC src)
target_include_directories(onora_core SYSTEM PUBLIC
    ${cgltf_SOURCE_DIR}
    ${stb_SOURCE_DIR}
    ${FFX_INCLUDE}
)
target_include_directories(onora_core SYSTEM PUBLIC ${FFX_INCLUDE})
target_compile_definitions(onora_core PUBLIC VERSION="${PROJECT_VERSION}${ONORA_VERSION_SUFFIX}" VK_NO_PROTOTYPES GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
target_link_libraries(onora_core PUBLIC glfw volk volk_headers GPUOpen::VulkanMemoryAllocator glm::glm meshoptimizer imgui Threads::Threads Jolt EnTT::EnTT glaze::glaze)
add_dependencies(onora_core shaders)

add_executable(editor apps/editor/main.cpp)
target_link_libraries(editor PRIVATE onora_core)

add_executable(runtime_sponza apps/runtime_sponza/main.cpp games/sponza/plugin.cpp)
target_link_libraries(runtime_sponza PRIVATE onora_core)
target_include_directories(runtime_sponza PRIVATE src ${CMAKE_SOURCE_DIR})

add_executable(runtime_cubes apps/runtime_cubes/main.cpp games/falling_cubes/plugin.cpp)
target_link_libraries(runtime_cubes PRIVATE onora_core)
target_include_directories(runtime_cubes PRIVATE src ${CMAKE_SOURCE_DIR})

add_executable(runtime_chase apps/runtime_chase/main.cpp games/cube_chase/plugin.cpp)
target_link_libraries(runtime_chase PRIVATE onora_core)
target_include_directories(runtime_chase PRIVATE src ${CMAKE_SOURCE_DIR})

add_executable(scene_test apps/scene_test/main.cpp)
target_link_libraries(scene_test PRIVATE onora_core)

add_executable(events_test apps/events_test/main.cpp)
target_link_libraries(events_test PRIVATE onora_core)
