file(GLOB_RECURSE SANDBOX_MODULE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/module/*.cpp)
add_library(sandbox_game_module SHARED ${SANDBOX_MODULE_SOURCES})
onora_warnings(sandbox_game_module)
target_include_directories(sandbox_game_module PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sandbox_game_module PRIVATE onora_runtime)
set_target_properties(sandbox_game_module PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

file(GLOB_RECURSE SANDBOX_APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/app/*.cpp)
if(ONORA_STATIC_GAME)
    add_executable(sandbox_game ${SANDBOX_APP_SOURCES} ${SANDBOX_MODULE_SOURCES})
    target_include_directories(sandbox_game PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(sandbox_game PRIVATE ONORA_STATIC_GAME_MODULE=1)
else()
    add_executable(sandbox_game ${SANDBOX_APP_SOURCES})
    add_dependencies(sandbox_game sandbox_game_module)
endif()
if(WIN32)
    set(_sandbox_module_name "sandbox_game_module${CMAKE_SHARED_LIBRARY_SUFFIX}")
else()
    set(_sandbox_module_name "libsandbox_game_module${CMAKE_SHARED_LIBRARY_SUFFIX}")
endif()
target_compile_definitions(sandbox_game PRIVATE SANDBOX_GAME_MODULE_NAME="${_sandbox_module_name}")
onora_warnings(sandbox_game)
target_link_libraries(sandbox_game PRIVATE onora_runtime)
add_dependencies(sandbox_game blutmond_shaders)
set_target_properties(sandbox_game PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
