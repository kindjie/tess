#include <tess/tess.h>

#include <string_view>

#if defined(_MSVC_LANG)
#define TESS_CONSUMER_CPLUSPLUS _MSVC_LANG
#else
#define TESS_CONSUMER_CPLUSPLUS __cplusplus
#endif
static_assert(TESS_CONSUMER_CPLUSPLUS >= 202002L,
              "tess::tess must raise its consumers to C++20");

static_assert(tess::library_version.major == TESS_EXPECTED_VERSION_MAJOR);
static_assert(tess::library_version.minor == TESS_EXPECTED_VERSION_MINOR);
static_assert(tess::library_version.patch == TESS_EXPECTED_VERSION_PATCH);
static_assert(std::string_view{TESS_VERSION_STRING} ==
              TESS_EXPECTED_VERSION_STRING);

int main() { return 0; }
