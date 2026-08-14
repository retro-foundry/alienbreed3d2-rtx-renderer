cmake_minimum_required(VERSION 3.16)

project(alienbreed3d2_rtx_renderer VERSION 0.1.0 LANGUAGES C CXX)

include(CMakeParseArguments)
include(FetchContent)

set(AB3D2_RTX_MODULE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL
    "Absolute path to the AB3D2 RTX renderer module" FORCE)

function(ab3d2_attach_rtx_renderer)
  set(one_value_args
      HOST_TARGET HOST_SOURCE_DIR MATERIAL_SOURCE_DIR FONTS_DIR FLOOR_SOURCE
      FLOOR_REMAP DISPLAY_PALETTE OUTPUT_ROOT)
  cmake_parse_arguments(RTX "" "${one_value_args}" "" ${ARGN})

  foreach(required_arg IN LISTS one_value_args)
    if(NOT RTX_${required_arg})
      message(FATAL_ERROR
              "ab3d2_attach_rtx_renderer requires ${required_arg}")
    endif()
  endforeach()
  if(NOT TARGET ${RTX_HOST_TARGET})
    message(FATAL_ERROR
            "RTX host target does not exist: ${RTX_HOST_TARGET}")
  endif()
  if(NOT TARGET SDL2-static)
    message(FATAL_ERROR "RTX renderer requires the host SDL2-static target")
  endif()

  find_package(Python3 REQUIRED COMPONENTS Interpreter)

  # Match the dependency revisions used by the pinned Q2RTX source. SDL
  # supplies the Vulkan loader entry point, so no installed SDK is required.
  FetchContent_Declare(
    VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG d4a196d8c84e032d27f999adcea3075517c1c97f
  )
  FetchContent_GetProperties(VulkanHeaders)
  if(NOT vulkanheaders_POPULATED)
    FetchContent_Populate(VulkanHeaders)
  endif()
  FetchContent_Declare(
    volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG 466085407d5d2f50583fd663c1d65f93a7709d3e
  )
  FetchContent_GetProperties(volk)
  if(NOT volk_POPULATED)
    FetchContent_Populate(volk)
  endif()

  set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
  set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
  set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
  set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
  set(ENABLE_PCH OFF CACHE BOOL "" FORCE)
  set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    glslang
    GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
    GIT_TAG 99ee11b0106b48f06fb9e2a324ba928b8316cc33
  )
  FetchContent_MakeAvailable(glslang)

  target_sources(${RTX_HOST_TARGET} PRIVATE
                 "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx.c")
  target_include_directories(${RTX_HOST_TARGET} PRIVATE
                             "${AB3D2_RTX_MODULE_DIR}/src")

  set(shader_source_dir "${AB3D2_RTX_MODULE_DIR}/src/shaders")
  set(shader_output_dir
      "${RTX_OUTPUT_ROOT}/rtx_shaders/${CMAKE_CFG_INTDIR}")
  set(shader_stage_dir
      "${RTX_OUTPUT_ROOT}/${CMAKE_CFG_INTDIR}/rtx_shaders")
  set(shader_sources)
  foreach(shader_name IN ITEMS
          primary.rgen direct.rgen indirect.rgen primary.rmiss shadow.rmiss
          primary.rchit temporal.comp atrous.comp compose.comp taau.comp
          tone_mapping_curve.comp composite.comp)
    list(APPEND shader_sources "${shader_source_dir}/${shader_name}")
  endforeach()
  # SPIR-V is part of the renderer's runtime ABI: ray-payload changes in an
  # included GLSL file must never leave an older, still-valid module beside
  # a newly linked host executable. Multi-config Visual Studio incremental
  # tracking has retained such an output despite newer inputs, so this small
  # shader set is deliberately rebuilt and staged on every RTX host build.
  add_custom_target(ab3d2_rtx_shaders
    COMMAND ${CMAKE_COMMAND} -E make_directory "${shader_output_dir}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${shader_stage_dir}"
    DEPENDS glslang-standalone
    SOURCES ${shader_sources}
  )
  foreach(shader_name IN ITEMS
          primary.rgen direct.rgen indirect.rgen primary.rmiss shadow.rmiss
          primary.rchit temporal.comp atrous.comp compose.comp taau.comp
          tone_mapping_curve.comp composite.comp)
    set(shader_source "${shader_source_dir}/${shader_name}")
    set(shader_output "${shader_output_dir}/${shader_name}.spv")
    add_custom_command(TARGET ab3d2_rtx_shaders POST_BUILD
      COMMAND $<TARGET_FILE:glslang-standalone>
              --target-env vulkan1.2 --quiet
              -I"${shader_source_dir}"
              -V "${shader_source}" -o "${shader_output}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${shader_output}"
              "${shader_stage_dir}/${shader_name}.spv"
      VERBATIM
    )
  endforeach()

  file(GLOB pbr_sheets CONFIGURE_DEPENDS
       "${RTX_MATERIAL_SOURCE_DIR}/*.png")
  set(material_output_dir
      "${RTX_OUTPUT_ROOT}/rtx_materials/${CMAKE_CFG_INTDIR}")
  set(material_manifest "${material_output_dir}/manifest.txt")
  add_custom_command(
    OUTPUT "${material_manifest}"
    COMMAND ${Python3_EXECUTABLE}
            "${AB3D2_RTX_MODULE_DIR}/tools/build_native_rtx_materials.py"
            --source-dir "${RTX_MATERIAL_SOURCE_DIR}"
            --fonts-dir "${RTX_FONTS_DIR}"
            --floor-source "${RTX_FLOOR_SOURCE}"
            --floor-remap "${RTX_FLOOR_REMAP}"
            --display-palette "${RTX_DISPLAY_PALETTE}"
            --output-dir "${material_output_dir}"
    DEPENDS
      "${AB3D2_RTX_MODULE_DIR}/tools/build_native_rtx_materials.py"
      "${AB3D2_RTX_MODULE_DIR}/tools/build_q2rtx_pbr_from_sheets.py"
      "${RTX_FLOOR_SOURCE}"
      "${RTX_FLOOR_REMAP}"
      "${RTX_DISPLAY_PALETTE}"
      "${RTX_FONTS_DIR}/ascii_font/ascii_font_green_black_atlas_v2.png"
      "${RTX_FONTS_DIR}/health_digits.png"
      "${RTX_FONTS_DIR}/ammo_digits.png"
      "${AB3D2_RTX_MODULE_DIR}/third_party/q2rtx_blue_noise/blue_noise_256x256x512.r16"
      ${pbr_sheets}
    VERBATIM
  )
  add_custom_target(ab3d2_rtx_materials DEPENDS "${material_manifest}")

  add_library(ab3d2_vulkan_rtx_platform STATIC
    "${volk_SOURCE_DIR}/volk.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_context.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_lights.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_lighting.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_materials.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_overlay.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_probe.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_scene.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_sky.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_sprites.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_targets.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_view_weapon.c"
    "${AB3D2_RTX_MODULE_DIR}/src/renderer_vulkan_rtx_world_vectors.c"
  )
  target_include_directories(ab3d2_vulkan_rtx_platform
    PUBLIC
      "${AB3D2_RTX_MODULE_DIR}/src"
      "${vulkanheaders_SOURCE_DIR}/include"
      "${volk_SOURCE_DIR}"
    PRIVATE "${RTX_HOST_SOURCE_DIR}"
  )
  target_link_libraries(ab3d2_vulkan_rtx_platform PUBLIC SDL2-static)
  target_compile_definitions(ab3d2_vulkan_rtx_platform
                             PUBLIC AB3D2_ENABLE_RTX=1)
  target_link_libraries(${RTX_HOST_TARGET} PRIVATE
                        ab3d2_vulkan_rtx_platform)
  target_compile_definitions(${RTX_HOST_TARGET} PRIVATE AB3D2_ENABLE_RTX=1)
  add_dependencies(${RTX_HOST_TARGET}
                   ab3d2_rtx_shaders ab3d2_rtx_materials)

  add_custom_command(TARGET ${RTX_HOST_TARGET} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${RTX_OUTPUT_ROOT}/rtx_materials/$<CONFIG>"
            "$<TARGET_FILE_DIR:${RTX_HOST_TARGET}>/rtx_materials"
    COMMENT "Stage Vulkan RTX material package"
  )
endfunction()
