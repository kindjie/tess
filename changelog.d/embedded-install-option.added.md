- Added the `TESS_INSTALL` CMake option (default `ON`). A parent project that
  embeds tess with `add_subdirectory` or FetchContent can set it `OFF` to keep
  tess headers and package files out of its own install tree.
