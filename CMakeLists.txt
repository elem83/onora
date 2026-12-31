cmake_minimum_required(VERSION 3.28)
project(onora VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ONORA_STATIC_GAME "Statically link game module into standalone executable" OFF)

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

if(NOT APPLE)
    find_program(MOLD_PROGRAM mold)
endif()
if(MOLD_PROGRAM)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-fuse-ld=mold" HAS_MOLD)
    if(HAS_MOLD)
        add_link_options("-fuse-ld=mold")
    endif()
endif()

foreach(check LINT FORMAT IWYU CPPCHECK ASAN TSAN MSAN)
    set(ONORA_${check} OFF CACHE BOOL "")
endforeach()

if(ONORA_LINT)
    find_program(T clang-tidy)
    if(T)
        set(CMAKE_CXX_CLANG_TIDY "${T}" "--config-file=${CMAKE_CURRENT_SOURCE_DIR}/.clang-tidy")
    endif()
endif()

if(ONORA_FORMAT)
    find_program(T clang-format)
    if(T)
        set(CMAKE_CXX_CLANG_FORMAT "${T}")
    endif()
endif()

if(ONORA_IWYU)
    find_program(T include-what-you-use)
    if(T)
        set(CMAKE_CXX_INCLUDE_WHAT_YOU_USE "${T}")
    endif()
endif()

if(ONORA_CPPCHECK)
    find_program(T cppcheck)
    if(T)
        set(CMAKE_CXX_CPPCHECK "${T}" "--enable=warning,performance,portability" "--inline-suppr")
    endif()
endif()

set(_sans "")
if(ONORA_ASAN)
    list(APPEND _sans address)
endif()
if(ONORA_TSAN)
    list(APPEND _sans thread)
endif()
if(ONORA_MSAN)
    list(APPEND _sans memory)
endif()
if(ONORA_ASAN)
    list(APPEND _sans undefined)
endif()
if(_sans)
    string(REPLACE ";" "," _san_list "${_sans}")
    add_compile_options(-fsanitize=${_san_list} -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${_san_list})
endif()

function(onora_warnings target)
    target_compile_options(${target} PRIVATE
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wall>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wextra>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wpedantic>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wshadow>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wconversion>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wsign-conversion>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wnull-dereference>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Woverloaded-virtual>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wformat=2>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wno-missing-designated-field-initializers>
    )
endfunction()

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/CPM.cmake)
set(CPM_SOURCE_CACHE "$ENV{HOME}/.cache/CPM" CACHE PATH "")
set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_simdjson TRUE CACHE BOOL "" FORCE)

set(ONORA_BLUTMOND_SOURCE_DIR "" CACHE PATH "")
if(NOT ONORA_BLUTMOND_SOURCE_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../blutmond/CMakeLists.txt")
    set(ONORA_BLUTMOND_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../blutmond" CACHE PATH "" FORCE)
endif()
if(ONORA_BLUTMOND_SOURCE_DIR)
    CPMAddPackage(NAME blutmond SOURCE_DIR "${ONORA_BLUTMOND_SOURCE_DIR}")
else()
    CPMAddPackage("gh:elem83/blutmond#main")
endif()
CPMAddPackage("gh:simdjson/simdjson#v5.1.0")

set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
CPMAddPackage(
    NAME JoltPhysics
    GITHUB_REPOSITORY jrouwe/JoltPhysics
    GIT_TAG v5.2.0
    SOURCE_SUBDIR Build
    EXCLUDE_FROM_ALL YES
)

CPMAddPackage(
    NAME ImGuizmo
    GITHUB_REPOSITORY CedricGuillemet/ImGuizmo
    GIT_TAG master
    DOWNLOAD_ONLY YES
)

CPMAddPackage(
    NAME imgui_node_editor
    GITHUB_REPOSITORY thedmd/imgui-node-editor
    GIT_TAG master
    DOWNLOAD_ONLY YES
)

file(GLOB_RECURSE ONORA_RUNTIME_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/*.cpp)
if(ONORA_STATIC_GAME)
    add_library(onora_runtime STATIC ${ONORA_RUNTIME_SOURCES})
else()
    add_library(onora_runtime SHARED ${ONORA_RUNTIME_SOURCES})
endif()
onora_warnings(onora_runtime)
target_include_directories(onora_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(onora_runtime PUBLIC blutmond_lib simdjson::simdjson Jolt ${CMAKE_DL_LIBS})

file(GLOB_RECURSE ONORA_EDITOR_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/editor/*.cpp)
set(IMGUI_NODE_EDITOR_SOURCES
    ${imgui_node_editor_SOURCE_DIR}/crude_json.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_canvas.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_node_editor.cpp
    ${imgui_node_editor_SOURCE_DIR}/imgui_node_editor_api.cpp)
set_source_files_properties(${ImGuizmo_SOURCE_DIR}/src/ImGuizmo.cpp ${IMGUI_NODE_EDITOR_SOURCES} PROPERTIES COMPILE_FLAGS "-w")
add_executable(onora_editor ${ONORA_EDITOR_SOURCES} ${ImGuizmo_SOURCE_DIR}/src/ImGuizmo.cpp ${IMGUI_NODE_EDITOR_SOURCES})
onora_warnings(onora_editor)
target_include_directories(onora_editor SYSTEM PRIVATE ${ImGuizmo_SOURCE_DIR}/src ${imgui_node_editor_SOURCE_DIR})
target_link_libraries(onora_editor PRIVATE onora_runtime)
add_dependencies(onora_editor blutmond_shaders)

file(GLOB_RECURSE ONORA_COOKER_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/apps/cooker/*.cpp)
add_executable(onora_cook ${ONORA_COOKER_SOURCES})
onora_warnings(onora_cook)
target_link_libraries(onora_cook PRIVATE onora_runtime)

file(GLOB_RECURSE GLTF_PHYSICS_BAKE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/apps/gltf_physics_bake/*.cpp)
add_executable(gltf_physics_bake ${GLTF_PHYSICS_BAKE_SOURCES})
onora_warnings(gltf_physics_bake)
target_link_libraries(gltf_physics_bake PRIVATE onora_runtime)

add_library(onora_capi SHARED ${CMAKE_CURRENT_SOURCE_DIR}/src/capi/onora_capi.cpp)
onora_warnings(onora_capi)
target_include_directories(onora_capi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(onora_capi PRIVATE onora_runtime)
if(UNIX AND NOT APPLE)
    target_link_options(onora_capi PRIVATE "-Wl,--exclude-libs,ALL")
endif()

add_executable(onora_material_tests tests/material_tests.cpp)
onora_warnings(onora_material_tests)
target_link_libraries(onora_material_tests PRIVATE onora_runtime)

add_subdirectory(games/sandbox)
