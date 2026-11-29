- Fixed the Conan package to give CMake consumers the shipped `tess` package
  config instead of a CMakeDeps-generated one, so `tess::tess` raises a
  consumer target to C++20 and versioned `find_package(tess <version>)`
  requests follow the native release and prerelease selection rules.
