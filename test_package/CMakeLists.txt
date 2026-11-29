cmake_minimum_required(VERSION 3.25)

project(tess_conan_consumer LANGUAGES CXX)

# Supplied by the caller (the release job passes the version it is
# releasing), not read back from the package under test.
if(NOT DEFINED TESS_EXPECTED_VERSION OR TESS_EXPECTED_VERSION STREQUAL "")
  message(FATAL_ERROR "TESS_EXPECTED_VERSION is required")
endif()
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)(-(.+))?$" parsed
       "${TESS_EXPECTED_VERSION}")
if(NOT parsed)
  message(FATAL_ERROR "TESS_EXPECTED_VERSION is not a SemVer version")
endif()
set(expected_numeric "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
set(expected_prerelease "${CMAKE_MATCH_5}")

# Same lookup a native installed-package consumer makes, so Conan users
# get the shipped version-selection rules: an exact release request must
# match, and a prerelease rejects every versioned request.
if(expected_prerelease STREQUAL "")
  find_package(tess ${expected_numeric} EXACT CONFIG REQUIRED)
else()
  find_package(tess CONFIG REQUIRED)
endif()
if(NOT tess_VERSION_STRING STREQUAL TESS_EXPECTED_VERSION)
  message(FATAL_ERROR
          "tess ${tess_VERSION_STRING} found; expected "
          "${TESS_EXPECTED_VERSION}")
endif()

add_executable(tess_conan_consumer main.cc)
target_link_libraries(tess_conan_consumer PRIVATE tess::tess)
target_compile_definitions(
  tess_conan_consumer
  PRIVATE
    TESS_EXPECTED_VERSION_MAJOR=${CMAKE_MATCH_1}
    TESS_EXPECTED_VERSION_MINOR=${CMAKE_MATCH_2}
    TESS_EXPECTED_VERSION_PATCH=${CMAKE_MATCH_3}
    TESS_EXPECTED_VERSION_STRING="${TESS_EXPECTED_VERSION}"
)
# A consumer target that asks for an older standard than the profile must
# still compile tess as C++20: the imported target carries the requirement.
set_target_properties(tess_conan_consumer PROPERTIES CXX_STANDARD 17)
