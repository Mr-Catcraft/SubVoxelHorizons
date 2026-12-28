cmake_minimum_required(VERSION 3.20)

project(SubVoxelHorizons LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glm)

FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4 GIT_SHALLOW TRUE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(fastnoiselite
    GIT_REPOSITORY https://github.com/Auburn/FastNoiseLite.git
    GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_GetProperties(fastnoiselite)
if(NOT fastnoiselite_POPULATED)
    FetchContent_Populate(fastnoiselite)
endif()

find_package(Vulkan REQUIRED)

add_executable(SubVoxelHorizons
    src/main.cpp

    src/app/camera.hpp
    src/app/game_settings.hpp

    src/block/voxel_format.hpp
    src/block/item.hpp
    src/block/item.cpp
    src/block/inventory.hpp
    src/block/inventory.cpp

    src/entity/entity.hpp
    src/entity/entity.cpp
    src/entity/entity_manager.hpp
    src/entity/entity_manager.cpp

    src/core/vulkan.hpp
    src/core/vulkan.cpp
    src/core/vulkan_device.cpp
    src/core/vulkan_swapchain.cpp
    src/core/vulkan_pipeline.cpp
    src/core/vulkan_resources.cpp
    src/core/vulkan_render.cpp

    src/core/voxel_volume.hpp

    src/world/chunk.cpp
    src/world/chunk.hpp
    src/world/chunk_slot_allocator.cpp
    src/world/chunk_slot_allocator.hpp
    src/world/mesher.cpp
    src/world/mesher.hpp
    src/world/mesher_impl.hpp
    src/world/raycast.cpp
    src/world/raycast.hpp
    src/world/world.cpp
    src/world/world.hpp
    src/world/light.hpp
    src/world/thread_pool.hpp
    src/world/far_mesh.hpp
    src/world/far_mesh.cpp
    src/world/far_world.hpp
    src/world/far_world.cpp

    src/world/gen/rng.hpp
    src/world/gen/noise.hpp
    src/world/gen/noise.cpp
    src/world/gen/simple_heightmap.hpp
    src/world/gen/simple_heightmap.cpp
    src/world/gen/climate.hpp
    src/world/gen/climate.cpp
    src/world/gen/biome.hpp
    src/world/gen/biome.cpp
    src/world/gen/terrain_generator.cpp
    src/world/gen/terrain_generator.hpp

    src/ui/ui_types.hpp
    src/ui/ui_layer.hpp
    src/ui/ui_manager.hpp
    src/ui/ui_manager.cpp
    src/ui/font_renderer.hpp
    src/ui/font_renderer.cpp
    src/ui/ui_renderer.hpp
    src/ui/ui_renderer.cpp

    src/ui/widgets/widget.hpp
    src/ui/widgets/panel.hpp
    src/ui/widgets/label.hpp
    src/ui/widgets/button.hpp
    src/ui/widgets/slider.hpp
    src/ui/widgets/scroll_view.hpp
    src/ui/widgets/checkbox.hpp

    src/ui/screens/debug_f3_hud.hpp
    src/ui/screens/debug_f3_hud.cpp
    src/ui/screens/pause_menu.hpp
    src/ui/screens/pause_menu.cpp
    src/ui/screens/settings_menu.hpp
    src/ui/screens/settings_menu.cpp
    src/ui/screens/world_hud.hpp
    src/ui/screens/world_hud.cpp

    src/platform/system_info.cpp
    src/platform/system_info.hpp
)

target_include_directories(SubVoxelHorizons PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${fastnoiselite_SOURCE_DIR}/Cpp"
)
target_link_libraries(SubVoxelHorizons PRIVATE Vulkan::Vulkan glfw glm::glm)
if (WIN32)
    target_link_libraries(SubVoxelHorizons PRIVATE psapi dxgi)
endif()

find_program(GLSLC glslc HINTS $ENV{VULKAN_SDK}/Bin)
set(SHADER_FILES
    assets/shaders/cube.vert
    assets/shaders/cube.frag
    assets/shaders/highlight.vert
    assets/shaders/highlight.frag
    assets/shaders/sky.vert
    assets/shaders/sky.frag
    assets/shaders/item.vert
    assets/shaders/item.frag
    assets/shaders/far.vert
    assets/shaders/far_water.vert
    assets/shaders/hud_bg.vert
    assets/shaders/hud_bg.frag
    assets/shaders/hud_text.vert
    assets/shaders/hud_text.frag
    assets/shaders/ui_blur.vert
    assets/shaders/ui_blur.frag
    assets/shaders/cull.comp
    assets/shaders/hiz_build.comp
    assets/shaders/hiz_downsample.comp
    assets/shaders/post.vert
    assets/shaders/post.frag
    assets/shaders/bloom_downsample.comp
    assets/shaders/bloom_upsample.comp
)
set(SHADER_OUTPUTS "")
foreach(SHADER ${SHADER_FILES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV "${CMAKE_BINARY_DIR}/shaders/${SHADER_NAME}.spv")
    add_custom_command(
        OUTPUT "${SPV}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND ${GLSLC} "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER}" -o "${SPV}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${SHADER}"
        COMMENT "Compiling ${SHADER_NAME}"
        VERBATIM
    )
    list(APPEND SHADER_OUTPUTS "${SPV}")
endforeach()
add_custom_target(Shaders DEPENDS ${SHADER_OUTPUTS})
add_dependencies(SubVoxelHorizons Shaders)
add_custom_command(TARGET SubVoxelHorizons POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_BINARY_DIR}/shaders"
        "$<TARGET_FILE_DIR:SubVoxelHorizons>/shaders"
)
