cmake_minimum_required(VERSION 3.20)
project(AnimatedCursor VERSION 1.1.0 LANGUAGES CXX)

if(WIN32)
    enable_language(RC)
elseif(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(cursor_core STATIC
    src/core/canvas2d.cpp
    src/core/config_store.cpp
    src/core/ani_loader.cpp
    src/core/particle_system.cpp
    src/core/chase_physics.cpp
    src/core/gltf_loader.cpp
    src/core/cursor_sprites.cpp
    src/core/hot_reload.cpp
    src/core/sdf_rig.cpp
    src/core/theme_registry.cpp
    src/core/app_controller.cpp
)

target_include_directories(cursor_core PUBLIC src)
target_compile_definitions(cursor_core PUBLIC AC_APP_VERSION="${PROJECT_VERSION}")

if(MSVC)
    target_compile_options(cursor_core PUBLIC /W4 /utf-8 /EHsc /permissive-)
else()
    target_compile_options(cursor_core PUBLIC -Wall -Wextra)
endif()

add_library(imgui_core STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
)
target_include_directories(imgui_core PUBLIC third_party/imgui)
if(MSVC)
    target_compile_options(imgui_core PRIVATE /W0 /utf-8 /EHsc)
else()
    target_compile_options(imgui_core PRIVATE -w)
endif()

add_library(cursor_themes STATIC
    src/themes/register_themes.cpp
    src/themes/humanoid/humanoid_sprite_pack.cpp
    src/themes/humanoid/humanoid_cosplay.cpp
    src/themes/humanoid/humanoid_layers.cpp
    src/themes/humanoid/humanoid_props.cpp
    src/themes/humanoid/humanoid_animator.cpp
    src/themes/humanoid/humanoid_mesh2d.cpp
    src/themes/humanoid/humanoid_facial.cpp
    src/themes/humanoid/humanoid_theme.cpp
    src/themes/humanoid/humanoid_catalog.cpp
    src/themes/model3d/model3d_theme.cpp
    src/themes/model3d/model3d_clips.cpp
    src/themes/agents/agent_theme.cpp
    src/themes/ani_anime/ani_anime_theme.cpp
    src/themes/toothless/toothless_theme.cpp
    src/themes/dog/dog_sdf3d_scene.cpp
    src/themes/dog/dog_renderer.cpp
    src/themes/dog/dog_theme.cpp
    src/themes/cat/cat_clips.cpp
    src/themes/cat/cat_theme.cpp
)

target_link_libraries(cursor_themes PUBLIC cursor_core)

if(WIN32)
    add_library(cursor_gpu STATIC
        src/gpu/d3d12/d3d12_device.cpp
        src/gpu/d3d12/d3d12_overlay_surface.cpp
        src/gpu/d3d12/d3d12_ui_surface.cpp
    )
    target_compile_definitions(cursor_gpu PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(cursor_gpu PUBLIC cursor_core imgui_core user32 gdi32)

    file(GLOB _ac_sdk_fxc_dirs "C:/Program Files (x86)/Windows Kits/10/bin/*/x64")
    if(_ac_sdk_fxc_dirs)
        list(SORT _ac_sdk_fxc_dirs COMPARE NATURAL ORDER DESCENDING)
    endif()
    find_program(AC_FXC_EXECUTABLE NAMES fxc fxc.exe HINTS "$ENV{WindowsSdkVerBinPath}/x64" ${_ac_sdk_fxc_dirs})
    set(AC_DOG_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/d3d12/shaders/dog_sdf3d.hlsl")
    set(AC_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(MAKE_DIRECTORY "${AC_GEN_DIR}")
    if(AC_FXC_EXECUTABLE)
        set(AC_DOG_VS_HDR "${AC_GEN_DIR}/dog_sdf3d_vs_dxbc.h")
        set(AC_DOG_PS_HDR "${AC_GEN_DIR}/dog_sdf3d_ps_dxbc.h")
        add_custom_command(
            OUTPUT "${AC_DOG_VS_HDR}"
            COMMAND "${AC_FXC_EXECUTABLE}" /nologo /T vs_5_0 /E vsMain /O3 /Ges /Fh "${AC_DOG_VS_HDR}" /Vn kDogSdf3DVsDxbc "${AC_DOG_SHADER_SRC}"
            DEPENDS "${AC_DOG_SHADER_SRC}"
            COMMENT "Precompiling dog_sdf3d.hlsl (vs_5_0 /O3)"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${AC_DOG_PS_HDR}"
            COMMAND "${AC_FXC_EXECUTABLE}" /nologo /T ps_5_0 /E psMain /O3 /Ges /Fh "${AC_DOG_PS_HDR}" /Vn kDogSdf3DPsDxbc "${AC_DOG_SHADER_SRC}"
            DEPENDS "${AC_DOG_SHADER_SRC}"
            COMMENT "Precompiling dog_sdf3d.hlsl (ps_5_0 /O3)"
            VERBATIM
        )
        target_sources(cursor_gpu PRIVATE "${AC_DOG_VS_HDR}" "${AC_DOG_PS_HDR}")
        target_compile_definitions(cursor_gpu PRIVATE AC_HAS_PRECOMPILED_DOG_SDF3D=1)
    else()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AC_DOG_SHADER_SRC}")
        file(READ "${AC_DOG_SHADER_SRC}" _ac_dog_hlsl_hex HEX)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "static_cast<char>(0x\\1)," _ac_dog_hlsl_bytes "${_ac_dog_hlsl_hex}")
        file(WRITE "${AC_GEN_DIR}/dog_sdf3d_hlsl_fallback.h"
            "#pragma once\nnamespace ac::gpu::d3d12_detail {\ninline constexpr char kDogSdf3DHlsl[] = {\n${_ac_dog_hlsl_bytes}0\n};\n}\n")
    endif()
    target_include_directories(cursor_gpu PRIVATE "${AC_GEN_DIR}")
elseif(APPLE)
    add_library(cursor_gpu STATIC src/gpu/metal/metal_backend.mm)
    set_source_files_properties(src/gpu/metal/metal_backend.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc;-std=c++23"
    )
    target_link_libraries(cursor_gpu PUBLIC cursor_core imgui_core "-framework Metal" "-framework QuartzCore" "-framework AppKit")
else()
    add_library(cursor_gpu STATIC src/gpu/vulkan/vulkan_backend.cpp)
    target_link_libraries(cursor_gpu PUBLIC cursor_core imgui_core ${CMAKE_DL_LIBS})
endif()

add_library(cursor_ui STATIC
    src/ui/imgui_sw_renderer.cpp
    src/ui/settings_panel.cpp
)
target_link_libraries(cursor_ui PUBLIC cursor_themes cursor_core cursor_gpu imgui_core)

if(WIN32)
    add_library(cursor_platform STATIC
        src/platform/win32/win32_cursor_guard.cpp
        src/platform/win32/win32_overlay.cpp
        src/platform/win32/win32_settings_window.cpp
        src/platform/win32/win32_platform.cpp
    )
    target_compile_definitions(cursor_platform PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(cursor_platform PUBLIC
        cursor_ui cursor_themes cursor_core cursor_gpu imgui_core
        user32 gdi32 shell32 ole32 windowscodecs shcore advapi32 dwmapi winmm
    )
elseif(APPLE)
    add_library(cursor_platform STATIC
        src/platform/macos/macos_platform.mm
    )
    set_source_files_properties(src/platform/macos/macos_platform.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc;-std=c++23"
    )
    target_link_libraries(cursor_platform PUBLIC
        cursor_ui cursor_themes cursor_core cursor_gpu imgui_core
        "-framework Cocoa"
        "-framework QuartzCore"
        "-framework CoreGraphics"
        "-framework ImageIO"
    )
else()
    add_library(cursor_platform STATIC
        src/platform/linux/x11_loader.cpp
        src/platform/linux/linux_platform.cpp
    )
    target_link_libraries(cursor_platform PUBLIC
        cursor_ui cursor_themes cursor_core cursor_gpu imgui_core
        ${CMAKE_DL_LIBS} pthread
    )
endif()

if(WIN32)
    add_executable(AnimatedCursor WIN32 src/app/main.cpp resources/app.rc)
    if(MSVC)
        target_link_options(AnimatedCursor PRIVATE /MANIFEST:NO)
    endif()
else()
    add_executable(AnimatedCursor src/app/main.cpp)
endif()

target_link_libraries(AnimatedCursor PRIVATE cursor_platform cursor_ui cursor_themes cursor_core cursor_gpu imgui_core)

if(MINGW)
    target_link_options(AnimatedCursor PRIVATE -municode)
endif()

add_custom_command(TARGET AnimatedCursor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/themes"
        "$<TARGET_FILE_DIR:AnimatedCursor>/themes"
    COMMENT "Copying themes directory next to AnimatedCursor"
)

add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE cursor_platform cursor_ui cursor_themes cursor_core cursor_gpu imgui_core)

# Install & CPack Rules (used by GitHub Actions release builds)
include(GNUInstallDirs)
if(WIN32)
    install(TARGETS AnimatedCursor RUNTIME DESTINATION .)
    install(DIRECTORY themes/ DESTINATION themes)
    install(FILES LICENSE README.md DESTINATION .)
    set(CPACK_GENERATOR "ZIP;NSIS")
    set(CPACK_PACKAGE_FILE_NAME "AnimatedCursor-Windows-x64")
    set(CPACK_NSIS_DISPLAY_NAME "AnimatedCursor")
    set(CPACK_NSIS_PACKAGE_NAME "AnimatedCursor")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_PACKAGE_EXECUTABLES "AnimatedCursor" "AnimatedCursor")
    set(CPACK_CREATE_DESKTOP_LINKS "AnimatedCursor")
elseif(UNIX AND NOT APPLE)
    install(TARGETS AnimatedCursor RUNTIME DESTINATION bin RENAME animated-cursor)
    install(DIRECTORY themes/ DESTINATION share/animated-cursor/themes)
    install(FILES packaging/linux/animated-cursor.desktop DESTINATION share/applications)
    install(FILES LICENSE README.md DESTINATION share/doc/animated-cursor)
    set(CPACK_GENERATOR "DEB;TGZ")
    set(CPACK_PACKAGE_NAME "animated-cursor")
    set(CPACK_PACKAGE_FILE_NAME "AnimatedCursor-Linux-x64")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "AnimatedCursor Contributors")
    set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6, libx11-6, libxfixes3")
    set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "Cross-platform lightweight animated cursor companion with anime, agent, and cosplay themes")
endif()
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VENDOR "AnimatedCursor")
include(CPack)
