cmake_minimum_required(VERSION 3.20)
project(spx_clicker LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(external/imgui)
add_subdirectory(external/implot)
add_subdirectory(external/ibapi)

include(FetchContent)
set(BUILD_TZ_LIB ON CACHE BOOL "" FORCE)
set(USE_SYSTEM_TZ_DB ON CACHE BOOL "" FORCE)
set(HAS_REMOTE_API OFF CACHE BOOL "" FORCE)
FetchContent_Declare(date GIT_REPOSITORY https://github.com/HowardHinnant/date.git GIT_TAG v3.0.1)
FetchContent_MakeAvailable(date)

# Normalize date targets across versions
if(NOT TARGET date::date)
  if(TARGET date)
    add_library(date::date ALIAS date)
  else()
    message(FATAL_ERROR "HowardHinnant/date header target not found (date::date/date)")
  endif()
endif()
if(TARGET date::tz)
  set(LTF_DATE_TZ_TARGET date::tz)
elseif(TARGET date-tz)
  add_library(date::tz ALIAS date-tz)
  set(LTF_DATE_TZ_TARGET date::tz)
elseif(TARGET tz)
  add_library(date::tz ALIAS tz)
  set(LTF_DATE_TZ_TARGET date::tz)
else()
  message(FATAL_ERROR "HowardHinnant/date tz target not found. Ensure BUILD_TZ_LIB=ON")
endif()

add_executable(spx_clicker
  src/main.cpp
  src/ib_client.cpp
  # engine and order manager are header-only templates in this setup
)

# Include paths for ImGui/ImPlot, IB API headers, and local headers
target_include_directories(spx_clicker PRIVATE
  ${CMAKE_SOURCE_DIR}/src
  ${CMAKE_SOURCE_DIR}/external/imgui
  ${CMAKE_SOURCE_DIR}/external/implot
  ${CMAKE_SOURCE_DIR}/external/ibapi
)

# Define to enable the date/tz code-path in main.cpp
target_compile_definitions(spx_clicker PRIVATE USE_DATE_TZ=1)

# Link libraries. On many Linux distros the GLFW lib is named 'glfw'. If your system uses 'glfw3', change accordingly.
target_link_libraries(spx_clicker PRIVATE
  imgui
  implot
  twsapi
  glfw
  GLEW
  GL
  pthread
  date::date
  ${LTF_DATE_TZ_TARGET}
)
