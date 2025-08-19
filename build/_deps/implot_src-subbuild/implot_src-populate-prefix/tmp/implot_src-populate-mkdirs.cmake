# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION ${CMAKE_VERSION}) # this file comes with cmake

# If CMAKE_DISABLE_SOURCE_CHANGES is set to true and the source directory is an
# existing directory in our source tree, calling file(MAKE_DIRECTORY) on it
# would cause a fatal error, even though it would be a no-op.
if(NOT EXISTS "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-src")
  file(MAKE_DIRECTORY "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-src")
endif()
file(MAKE_DIRECTORY
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-build"
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix"
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/tmp"
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/src/implot_src-populate-stamp"
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/src"
  "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/src/implot_src-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/src/implot_src-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/sarah/Programming/LaminarTradingFlow/build/_deps/implot_src-subbuild/implot_src-populate-prefix/src/implot_src-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
