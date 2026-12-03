cmake_minimum_required(VERSION 3.24)
project(AbsensCraft VERSION 0.1.0 LANGUAGES CXX)

option(ABSENSCRAFT_BUILD_GHOSTPUNK_RUNTIME "Build the GhostPunk JNI runtime adapter" OFF)
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/imgui")
if(WIN32 AND NOT EXISTS "${IMGUI_DIR}/imgui.h")
    message(FATAL_ERROR "Dear ImGui is missing. It is a git submodule: run 'git submodule update --init' (or clone with --recursive).")
endif()

add_library(absenscraft_voxel_core STATIC
    src/json_value.cpp
    src/block_workspace.cpp
    src/procedure_codegen.cpp
    src/mod_codegen.cpp
    src/creature_codegen.cpp
    src/voxel_model.cpp
    src/agent_protocol.cpp
)
target_include_directories(absenscraft_voxel_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_library(absenscraft_engine STATIC
    src/voxel_engine.cpp
    src/engine_block_catalog.cpp
    src/engine_scene.cpp
    src/engine_runtime.cpp
    src/engine_sanity.cpp
)
target_include_directories(absenscraft_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/ghostpunk" ABSENSCRAFT_GHOSTPUNK_DIR)
add_library(absenscraft_preview STATIC
    src/world_preview.cpp
    src/preview_procedure.cpp
    src/preview_project.cpp
)
target_include_directories(absenscraft_preview PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(absenscraft_preview PUBLIC "ABSENSCRAFT_GHOSTPUNK_ROOT=\"${ABSENSCRAFT_GHOSTPUNK_DIR}\"")
target_link_libraries(absenscraft_preview PUBLIC absenscraft_engine absenscraft_voxel_core)

if(WIN32)
    add_library(absenscraft_engine_d3d11 STATIC src/voxel_d3d11_renderer.cpp)
    target_include_directories(absenscraft_engine_d3d11 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(absenscraft_engine_d3d11 PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(absenscraft_engine_d3d11 PUBLIC absenscraft_engine d3d11 d3dcompiler)
endif()

if(ABSENSCRAFT_BUILD_GHOSTPUNK_RUNTIME)
    if(NOT JAVA_HOME)
        message(FATAL_ERROR "Set JAVA_HOME to the JDK used for GhostPunk's native bridge.")
    endif()
    if(WIN32)
        set(JNI_PLATFORM_INCLUDE "${JAVA_HOME}/include/win32")
    elseif(APPLE)
        set(JNI_PLATFORM_INCLUDE "${JAVA_HOME}/include/darwin")
    else()
        set(JNI_PLATFORM_INCLUDE "${JAVA_HOME}/include/linux")
    endif()
    if(NOT EXISTS "${JAVA_HOME}/include/jni.h" OR NOT EXISTS "${JNI_PLATFORM_INCLUDE}/jni_md.h")
        message(FATAL_ERROR "JAVA_HOME does not contain JNI headers: ${JAVA_HOME}")
    endif()
    add_library(absenscraft_ghostpunk_runtime SHARED
        src/engine_sanity.cpp
        src/ghostpunk_sanity_jni.cpp
    )
    target_include_directories(absenscraft_ghostpunk_runtime PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${JAVA_HOME}/include"
        "${JNI_PLATFORM_INCLUDE}"
    )
    set_target_properties(absenscraft_ghostpunk_runtime PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
    )
    if(WIN32)
        set_target_properties(absenscraft_ghostpunk_runtime PROPERTIES PREFIX "")
    endif()
endif()

if(WIN32)
add_executable(AbsensCraft WIN32
    src/main.cpp
    src/minecraft_dev_project.cpp
    src/setup_metadata.cpp
    src/voxel_viewport.cpp
    src/world_preview_panel.cpp
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/imgui_demo.cpp
    imgui/backends/imgui_impl_win32.cpp
    imgui/backends/imgui_impl_dx11.cpp
)
set(ABSENSCRAFT_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/absenscraft_icon.rc")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/absenscraft.rc.in" "${ABSENSCRAFT_ICON_RC}" @ONLY)
target_sources(AbsensCraft PRIVATE "${ABSENSCRAFT_ICON_RC}")
set_target_properties(AbsensCraft PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

target_include_directories(AbsensCraft PRIVATE
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
)

target_compile_definitions(AbsensCraft PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    "ABSENSCRAFT_VERSION=L\"${PROJECT_VERSION}\"")
target_link_libraries(AbsensCraft PRIVATE d3d11 dxgi d3dcompiler dwmapi winhttp bcrypt shell32)
target_link_libraries(AbsensCraft PRIVATE absenscraft_voxel_core absenscraft_engine absenscraft_engine_d3d11 absenscraft_preview)

add_custom_command(TARGET AbsensCraft POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:AbsensCraft>/resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/resources/absenscraft.ico" "$<TARGET_FILE_DIR:AbsensCraft>/resources/absenscraft.ico"
)

if(MSVC)
    target_compile_options(AbsensCraft PRIVATE /W4 /permissive- /utf-8)
    target_link_options(AbsensCraft PRIVATE /ENTRY:mainCRTStartup)
else()
    target_compile_options(AbsensCraft PRIVATE -Wall -Wextra -Wpedantic)
endif()
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(AbsensCraftVoxelTests tests/voxel_model_tests.cpp)
    target_link_libraries(AbsensCraftVoxelTests PRIVATE absenscraft_preview)
    add_test(NAME AbsensCraftVoxelTests COMMAND AbsensCraftVoxelTests)
endif()
