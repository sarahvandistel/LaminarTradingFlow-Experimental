file(GLOB SOURCES "*.cpp")
file(GLOB HEADERS "*.h")
set(twsapi_VERSION 9.79.02)

# Intel Decimal Floating-Point Math Library (libbid)
# Allow explicit override via -DBID_LIB=/abs/path/libbid.{a,so}
# Or root via -DBID_ROOT=/abs/prefix (searches lib/ and lib64)
set(BID_LIB "" CACHE FILEPATH "Path to Intel Decimal lib (libbid.{a,so}). If set, will be used.")
set(BID_ROOT "" CACHE PATH "Root path containing Intel Decimal lib under lib/ or lib64.")

# Build as shared or static (static can avoid -fPIC requirements on libbid.a)
option(TWSAPI_BUILD_SHARED "Build twsapi as a shared library" ON)
set(_twsapi_type SHARED)
if(NOT TWSAPI_BUILD_SHARED)
  set(_twsapi_type STATIC)
endif()

set(_BID_LIB "")
if(BID_LIB AND EXISTS "${BID_LIB}")
  set(_BID_LIB "${BID_LIB}")
else()
  if(BID_ROOT AND EXISTS "${BID_ROOT}")
    find_library(_BID_LIB NAMES bid bid2
      PATHS "${BID_ROOT}"
      HINTS "${BID_ROOT}"
      PATH_SUFFIXES lib lib64
    )
  else()
    # Also honor env BID_ROOT if provided
    find_library(_BID_LIB NAMES bid bid2
      HINTS $ENV{BID_ROOT}
      PATH_SUFFIXES lib lib64
    )
  endif()
endif()

if(_BID_LIB)
  message(STATUS "Using libbid: ${_BID_LIB}")
else()
  message(WARNING "libbid not found; building fallback shim (reduced precision)")
  list(APPEND SOURCES bid_shim.cpp)
endif()

add_library(twsapi ${_twsapi_type} ${SOURCES})
# On Windows (including MinGW), link against Winsock 2
if( WIN32 )
    target_link_libraries( twsapi
        PUBLIC
        ws2_32
    )
endif()
if( MSVC )
    target_compile_options( twsapi PRIVATE /W3 )
else()
    target_compile_options( twsapi PRIVATE -Wall -Wextra -pedantic -Wno-unused-parameter )
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GCC 13/14 false-positive on std::vector<char>::insert path used in ESocket.cpp
        target_compile_options(twsapi PRIVATE -Wno-stringop-overflow)
    endif()
endif()
set_target_properties(twsapi
    PROPERTIES
    PREFIX "lib"
    DEBUG_POSTFIX "d"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    PUBLIC_HEADER "${HEADERS}"
)
# Link libbid; PUBLIC so consumers get it when twsapi is static
if(_BID_LIB)
  target_link_libraries(twsapi PUBLIC ${_BID_LIB})
endif()
install(TARGETS twsapi EXPORT twsapi-targets PUBLIC_HEADER DESTINATION include/twsapi LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)