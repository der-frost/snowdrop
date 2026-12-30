cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets Core)
find_package(CURL REQUIRED)
target_link_libraries(
  ${CMAKE_PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Widgets CURL::libcurl
)

target_compile_options(
  ${CMAKE_PROJECT_NAME}
  PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
)
set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES AUTOMOC ON)
if(MSVC)
  # Keine Ordnernamen vom Baurechner in die DLL schreiben
  target_link_options(${CMAKE_PROJECT_NAME} PRIVATE "/PDBALTPATH:$<TARGET_PDB_FILE_NAME:${CMAKE_PROJECT_NAME}>")
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/downloader.cpp
    src/downloader.hpp
    src/drop-dock.cpp
    src/drop-dock.hpp
    src/http.hpp
    src/overlay.cpp
    src/overlay.hpp
    src/plugin-main.cpp
    src/position-dialog.cpp
    src/position-dialog.hpp
    src/settings.cpp
    src/settings.hpp
    src/update-check.cpp
    src/update-check.hpp
    src/video-preview.cpp
    src/video-preview.hpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
