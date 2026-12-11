cmake_minimum_required(VERSION 3.20)
project(VulkanGame LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# --- GLM ---
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glm)

# --- GLFW ---
FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4 GIT_SHALLOW TRUE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)

# --- FastNoiseLite (header-only, MIT) ---
FetchContent_Declare(fastnoiselite
    GIT_REPOSITORY https://github.com/Auburn/FastNoiseLite.git
    GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_GetProperties(fastnoiselite)
if(NOT fastnoiselite_POPULATED)
    FetchContent_Populate(fastnoiselite)
endif()
# FastNoiseLite.h is at ${fastnoiselite_SOURCE_DIR}/Cpp/FastNoiseLite.h

# --- Vulkan ---
find_package(Vulkan REQUIRED)

# --- Sources ---
add_executable(VulkanGame
    main.cpp
    app/camera.hpp

    core/vulkan.hpp
    core/vulkan.cpp
    core/vulkan_device.cpp
    core/vulkan_swapchain.cpp
    core/vulkan_pipeline.cpp
    core/vulkan_resources.cpp
    core/vulkan_render.cpp

    world/voxel_format.hpp
    world/chunk.cpp
    world/chunk.hpp
    world/chunk_slot_allocator.cpp
    world/chunk_slot_allocator.hpp
    world/mesher.cpp
    world/mesher.hpp
    world/raycast.cpp
    world/raycast.hpp
    world/world.cpp
    world/world.hpp
    world/thread_pool.hpp

    world/gen/rng.hpp
    world/gen/noise.hpp
    world/gen/noise.cpp
    world/gen/simple_heightmap.hpp
    world/gen/simple_heightmap.cpp
    world/gen/climate.hpp
    world/gen/climate.cpp
    world/gen/biome.hpp
    world/gen/biome.cpp
    world/gen/biome_dump.hpp
    world/gen/biome_dump.cpp
    world/gen/terrain_generator.cpp
    world/gen/terrain_generator.hpp

    gui/hud.cpp
    gui/hud.hpp

    platform/system_info.cpp
    platform/system_info.hpp
)

target_include_directories(VulkanGame PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${fastnoiselite_SOURCE_DIR}/Cpp)
target_link_libraries(VulkanGame PRIVATE Vulkan::Vulkan glfw glm::glm)
if (WIN32)
    target_link_libraries(VulkanGame PRIVATE psapi dxgi)
endif()

# --- Shaders ---
find_program(GLSLC glslc HINTS $ENV{VULKAN_SDK}/Bin)
set(SHADER_FILES
    shaders/cube.vert
    shaders/cube.frag

    shaders/highlight.vert
    shaders/highlight.frag
    shaders/sky.vert
    shaders/sky.frag

    shaders/hud_bg.vert
    shaders/hud_bg.frag
    shaders/hud_text.vert
    shaders/hud_text.frag

    shaders/cull.comp
    shaders/hiz_build.comp
    shaders/hiz_downsample.comp

    shaders/post.vert
    shaders/post.frag
    shaders/bloom_downsample.comp
    shaders/bloom_upsample.comp
)
set(SHADER_OUTPUTS "")
foreach(SHADER ${SHADER_FILES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV ${CMAKE_BINARY_DIR}/shaders/${SHADER_NAME}.spv)
    add_custom_command(OUTPUT ${SPV}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
        COMMAND ${GLSLC} ${CMAKE_SOURCE_DIR}/${SHADER} -o ${SPV}
        DEPENDS ${CMAKE_SOURCE_DIR}/${SHADER}
        COMMENT "Compiling ${SHADER_NAME}")
    list(APPEND SHADER_OUTPUTS ${SPV})
endforeach()
add_custom_target(Shaders DEPENDS ${SHADER_OUTPUTS})
add_dependencies(VulkanGame Shaders)
add_custom_command(TARGET VulkanGame POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_BINARY_DIR}/shaders
        $<TARGET_FILE_DIR:VulkanGame>/shaders)
