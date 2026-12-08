cmake_minimum_required(VERSION 3.20)
project(VulkanGame LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Vulkan REQUIRED)
find_program(GLSLC_EXECUTABLE glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/Bin32")
if(NOT GLSLC_EXECUTABLE)
    message(FATAL_ERROR "glslc not found. Check VULKAN_SDK.")
endif()

include(FetchContent)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
)
FetchContent_MakeAvailable(glm)

set(SHADER_SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shader)
set(SHADER_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT_DIR})

set(SHADERS
    ${SHADER_SRC_DIR}/cube.vert
    ${SHADER_SRC_DIR}/cube.frag
    ${SHADER_SRC_DIR}/hud_bg.vert
    ${SHADER_SRC_DIR}/hud_bg.frag
    ${SHADER_SRC_DIR}/hud_text.vert
    ${SHADER_SRC_DIR}/hud_text.frag

    ${SHADER_SRC_DIR}/highlight.vert
    ${SHADER_SRC_DIR}/highlight.frag

    ${SHADER_SRC_DIR}/cull.comp
    ${SHADER_SRC_DIR}/hiz_build.comp
)

set(COMPILED_SHADERS "")
foreach(SHADER ${SHADERS})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV_OUT ${SHADER_OUT_DIR}/${SHADER_NAME}.spv)
    add_custom_command(
        OUTPUT ${SPV_OUT}
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER} -o ${SPV_OUT}
        DEPENDS ${SHADER}
        COMMENT "Compiling shader ${SHADER_NAME} -> ${SHADER_NAME}.spv"
    )
    list(APPEND COMPILED_SHADERS ${SPV_OUT})
endforeach()

add_custom_target(Shaders ALL DEPENDS ${COMPILED_SHADERS})

file(GLOB_RECURSE GAME_SOURCES
    "${CMAKE_SOURCE_DIR}/main.cpp"
    "${CMAKE_SOURCE_DIR}/core/*.cpp"
    "${CMAKE_SOURCE_DIR}/world/*.cpp"
    "${CMAKE_SOURCE_DIR}/gui/*.cpp"
)

add_executable(VulkanGame ${GAME_SOURCES})

add_dependencies(${PROJECT_NAME} Shaders)

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${SHADER_OUT_DIR}" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
    COMMENT "Copying compiled shaders next to executable"
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${glm_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    Vulkan::Vulkan
    glfw
)

if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        psapi
        dxgi
    )
endif()
