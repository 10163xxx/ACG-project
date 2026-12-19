cmake_minimum_required(VERSION 3.20)

project(ACGPathTracer LANGUAGES CXX)

find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Intel embree: SIMD ray-traversal kernels, vendored as prebuilt
# binaries in third_party/embree. Only the path tracer links it; a
# missing checkout simply builds the renderer on its own BVH.
set(ACG_EMBREE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/embree)

if(EXISTS ${ACG_EMBREE_DIR}/lib/embree3.lib)
    add_library(embree3 SHARED IMPORTED)

    set_target_properties(embree3 PROPERTIES
        IMPORTED_IMPLIB ${ACG_EMBREE_DIR}/lib/embree3.lib
        INTERFACE_INCLUDE_DIRECTORIES ${ACG_EMBREE_DIR}/include
    )

    set(ACG_WITH_EMBREE ON)
endif()

add_executable(path_tracer
    src/main.cpp
    src/scene/gallery_scenes.cpp
    src/scene/greenhouse_scene.cpp
    src/scene/obj_scene.cpp
    src/scene/scene_factory.cpp
    src/scene/showcase_scene.cpp
    src/scene/test_scene.cpp
)

target_include_directories(path_tracer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(path_tracer PRIVATE Threads::Threads)

if(ACG_WITH_EMBREE)
    target_link_libraries(path_tracer PRIVATE embree3)
    target_compile_definitions(path_tracer PRIVATE ACG_WITH_EMBREE=1)

    add_custom_command(TARGET path_tracer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${ACG_EMBREE_DIR}/bin/embree3.dll
            ${ACG_EMBREE_DIR}/bin/tbb12.dll
            $<TARGET_FILE_DIR:path_tracer>
    )
endif()

add_executable(test_materials
    tests/test_materials.cpp
)

target_include_directories(test_materials PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

enable_testing()

add_test(
    NAME MaterialTests
    COMMAND test_materials
)


add_executable(test_geometry
    tests/test_geometry.cpp
)

target_include_directories(test_geometry PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME GeometryTests
    COMMAND test_geometry
)

add_executable(test_bvh
    tests/test_bvh.cpp
)

target_include_directories(test_bvh PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME BVHTests
    COMMAND test_bvh
)

add_executable(benchmark_bvh
    tests/benchmark_bvh.cpp
)

target_include_directories(benchmark_bvh PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_executable(test_textures
    tests/test_textures.cpp
)

target_include_directories(test_textures PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME TextureTests
    COMMAND test_textures
)

add_executable(test_path_tracer
    tests/test_path_tracer.cpp
)

target_include_directories(test_path_tracer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME PathTracerTests
    COMMAND test_path_tracer
)

add_executable(test_sphere_sampling
    tests/test_sphere_sampling.cpp
)

target_include_directories(test_sphere_sampling PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME SphereSamplingTests
    COMMAND test_sphere_sampling
)

add_executable(test_nee
    tests/test_nee.cpp
)

target_include_directories(test_nee PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME NEETests
    COMMAND test_nee
)
add_executable(test_normal_mapping
    tests/test_normal_mapping.cpp
)

target_include_directories(test_normal_mapping PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME NormalMappingTests
    COMMAND test_normal_mapping
)
add_executable(test_mesh
    tests/test_mesh.cpp
)

target_include_directories(test_mesh PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME MeshTests
    COMMAND test_mesh
)

add_executable(test_mis
    tests/test_mis.cpp
)

target_include_directories(test_mis PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME MISTests
    COMMAND test_mis
)

add_executable(test_obj_loader
    tests/test_obj_loader.cpp
)

target_include_directories(test_obj_loader PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME ObjLoaderTests
    COMMAND test_obj_loader
)

add_executable(test_obj_integration
    tests/test_obj_integration.cpp
)

target_include_directories(test_obj_integration PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

add_test(
    NAME ObjIntegrationTests
    COMMAND test_obj_integration
)

add_executable(embree_smoke
    tests/embree_smoke.cpp
)

target_include_directories(embree_smoke PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(ACG_WITH_EMBREE)
    target_link_libraries(embree_smoke PRIVATE embree3)
    target_compile_definitions(embree_smoke PRIVATE ACG_WITH_EMBREE=1)

    add_custom_command(TARGET embree_smoke POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${ACG_EMBREE_DIR}/bin/embree3.dll
            ${ACG_EMBREE_DIR}/bin/tbb12.dll
            $<TARGET_FILE_DIR:embree_smoke>
    )
endif()

add_test(
    NAME EmbreeSmokeTests
    COMMAND embree_smoke
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

# Keep assert() active in every configuration.
# Release rendering remains optimized; only test targets undefine NDEBUG.
function(enable_test_assertions target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
endfunction()

set(ACG_TEST_TARGETS
    test_materials
    test_geometry
    test_bvh
    test_textures
    test_path_tracer
    test_sphere_sampling
    test_nee
    test_normal_mapping
    test_mesh
    test_mis
    test_obj_loader
    test_obj_integration
)

foreach(test_target IN LISTS ACG_TEST_TARGETS)
    enable_test_assertions(${test_target})
endforeach()