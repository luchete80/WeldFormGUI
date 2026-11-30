cmake_minimum_required(VERSION 3.10 FATAL_ERROR)
project(imgui-vtk)

option(BUILD_PYTHON "Build Python scripting and bindings" OFF)

include_directories("${CMAKE_SOURCE_DIR}")
include_directories("${CMAKE_SOURCE_DIR}/src")
include_directories("${CMAKE_SOURCE_DIR}/freeglut-3.2.1/include")
include_directories("${CMAKE_SOURCE_DIR}/glew-cmake-2.2.0/include")
include_directories("${CMAKE_SOURCE_DIR}/common")
include_directories("${CMAKE_SOURCE_DIR}/Include")
include_directories("${CMAKE_SOURCE_DIR}/include_logl")
include_directories("${CMAKE_SOURCE_DIR}/glad/include")
include_directories("${CMAKE_SOURCE_DIR}/configuration")
include_directories("${CMAKE_SOURCE_DIR}/App")
include_directories("${CMAKE_SOURCE_DIR}/libs")

include_directories("${CMAKE_SOURCE_DIR}/libs/")
include_directories("${CMAKE_SOURCE_DIR}/libs/json")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/api")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/src/common")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/src/geo")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/src/graphics")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/src/mesh")
include_directories("${CMAKE_SOURCE_DIR}/libs/gmsh/src/numeric")
if(win32)
include_directories("${VTK_INCLUDE_DIR}")
endif()
set (gl3w_dir "${CMAKE_SOURCE_DIR}/libs/gl3w")
set (imgui_dir "${CMAKE_SOURCE_DIR}/libs/imgui") ###NOT THE 1.87 ONE, WHICH FAILS!
#libs
# ########### GAME ########
option(WFG_BUILD_GEOMETRY_TESTS "Build headless approach-to-contact geometry tests" ON)
option(WFG_BUILD_CONTACT_IO_TESTS "Build headless contact settings input IO tests" ON)
option(WFG_BUILD_ANGULAR_MOTION_PROJECT_IO_TESTS "Build headless angular BC project IO tests" ON)
option(WFG_BUILD_INITIAL_STATE_VTK_TESTS "Build headless initial-state VTK reader tests" ON)
add_subdirectory("libs")
if(WFG_BUILD_GEOMETRY_TESTS OR WFG_BUILD_CONTACT_IO_TESTS OR WFG_BUILD_ANGULAR_MOTION_PROJECT_IO_TESTS OR WFG_BUILD_INITIAL_STATE_VTK_TESTS)
    enable_testing()
endif()
add_subdirectory("src")

add_custom_target(copy_demos
    COMMAND ${CMAKE_COMMAND} -E make_directory
        ${CMAKE_BINARY_DIR}/examples
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/examples
        ${CMAKE_BINARY_DIR}/examples
    COMMENT "Copying examples folder to build directory"
)


if (WIN32)
include_directories ("${GMSH_DIR}/include")
endif()


#renderer
#add_subdirectory("OpenGLWindow")

#add_subdirectory("tests")
