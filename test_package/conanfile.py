import os

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.build import can_run
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout


class TessTestPackage(ConanFile):
  settings = "os", "arch", "compiler", "build_type"
  generators = "CMakeDeps"
  test_type = "explicit"

  def requirements(self):
    self.requires(self.tested_reference_str)

  def layout(self):
    cmake_layout(self)

  def generate(self):
    # The expected version comes from the caller, never from the
    # reference under test, so a recipe that reports the wrong version
    # cannot also supply the value it is checked against.
    expected = os.environ.get("TESS_EXPECTED_VERSION", "")
    if not expected:
      raise ConanInvalidConfiguration(
        "set TESS_EXPECTED_VERSION to the tess version being tested"
      )
    toolchain = CMakeToolchain(self)
    toolchain.cache_variables["TESS_EXPECTED_VERSION"] = expected
    toolchain.generate()

  def build(self):
    cmake = CMake(self)
    cmake.configure()
    cmake.build()

  def test(self):
    if can_run(self):
      self.run(
        os.path.join(self.cpp.build.bindir, "tess_conan_consumer"),
        env="conanrun",
      )
