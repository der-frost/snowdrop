# CMake Windows build dependencies module

include_guard(GLOBAL)

# snowdrop: Mit OBS_SDK_DIR werden fertige Abhaengigkeiten ausserhalb des
# Projektordners benutzt (siehe build.ps1), statt sie nach .deps zu laden.
if(OBS_SDK_DIR)
  list(PREPEND CMAKE_PREFIX_PATH "${OBS_SDK_DIR}/obs-sdk" "${OBS_SDK_DIR}/obs-deps" "${OBS_SDK_DIR}/qt6")
  list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
  return()
endif()

include(buildspec_common)

# _check_dependencies_windows: Set up Windows slice for _check_dependencies
function(_check_dependencies_windows)
  set(arch ${CMAKE_VS_PLATFORM_NAME})
  set(platform windows-${arch})

  set(dependencies_dir "${CMAKE_CURRENT_SOURCE_DIR}/.deps")
  set(prebuilt_filename "windows-deps-VERSION-ARCH-REVISION.zip")
  set(prebuilt_destination "obs-deps-VERSION-ARCH")
  set(qt6_filename "windows-deps-qt6-VERSION-ARCH-REVISION.zip")
  set(qt6_destination "obs-deps-qt6-VERSION-ARCH")
  set(obs-studio_filename "VERSION.zip")
  set(obs-studio_destination "obs-studio-VERSION")
  set(dependencies_list prebuilt qt6 obs-studio)

  _check_dependencies()
endfunction()

_check_dependencies_windows()
