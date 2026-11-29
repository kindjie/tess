"""Tests for the Conan recipe and vcpkg overlay port.

A version or option set restated in three places drifts silently, and
the failure surfaces as a broken package for a consumer rather than a
red build here. These tests pin every restatement against the single
source of truth.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

# The options a packaged install must set, matching the consumer
# preset: no developer facilities and no optional integrations.
CONSUMER_OPTIONS = (
  "TESS_BUILD_TESTING",
  "TESS_BUILD_EXAMPLES",
  "TESS_BUILD_BENCHMARKS",
  "TESS_BUILD_DOCS",
  "TESS_ENABLE_ENTT",
  "TESS_ENABLE_FLECS",
)


def declared_version() -> str:
  text = (REPO / "cmake" / "tess-version.cmake").read_text(encoding="utf-8")
  match = re.search(r"set\(TESS_VERSION\s+([0-9.]+)\)", text)
  prerelease = re.search(
    r'set\(TESS_VERSION_PRERELEASE\s+"([^"]*)"\)', text
  )
  assert match is not None, "TESS_VERSION not found"
  assert prerelease is not None, "TESS_VERSION_PRERELEASE not found"
  suffix = f"-{prerelease.group(1)}" if prerelease.group(1) else ""
  return match.group(1) + suffix


def test_vcpkg_port_version_matches_the_project():
  manifest = json.loads(
    (REPO / "ports" / "tess" / "vcpkg.json").read_text(encoding="utf-8")
  )

  packaged_version = manifest.get("version-semver", manifest.get("version"))
  assert packaged_version == declared_version()


def test_conan_recipe_reads_the_version_rather_than_restating_it():
  recipe = (REPO / "conanfile.py").read_text(encoding="utf-8")

  # The recipe must derive the version from tess-version.cmake. A
  # literal would be a fourth place to forget.
  assert "tess-version.cmake" in recipe
  assert not re.search(r'version\s*=\s*"[0-9]+\.[0-9]+\.[0-9]+"', recipe)


def test_both_recipes_configure_the_consumer_option_set():
  recipe = (REPO / "conanfile.py").read_text(encoding="utf-8")
  portfile = (
    REPO / "ports" / "tess" / "portfile.cmake"
  ).read_text(encoding="utf-8")

  for option in CONSUMER_OPTIONS:
    assert option in recipe, f"conan recipe does not set {option}"
    assert f"-D{option}=OFF" in portfile, f"portfile does not set {option}"


def test_vcpkg_port_declares_header_only_layout():
  portfile = (
    REPO / "ports" / "tess" / "portfile.cmake"
  ).read_text(encoding="utf-8")

  # A header-only port must remove the debug tree and any lib
  # directory, or vcpkg's post-build checks fail the port.
  assert 'file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug")' in portfile
  assert 'file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/lib")' in portfile
  assert "vcpkg_install_copyright" in portfile


def test_vcpkg_overlay_builds_the_checkout_without_a_release_archive():
  portfile = (
    REPO / "ports" / "tess" / "portfile.cmake"
  ).read_text(encoding="utf-8")

  # This is a checkout overlay, not a central-registry recipe. Downloading
  # the release whose archive contains this portfile makes SHA512
  # self-referential and leaves an unreleased checkout unusable.
  assert "vcpkg_from_github" not in portfile
  assert "SHA512" not in portfile
  assert "CMAKE_CURRENT_LIST_DIR" in portfile
  assert 'SOURCE_PATH "${SOURCE_PATH}"' in portfile


def test_vcpkg_checkout_overlay_disables_binary_cache_in_documented_flow():
  packaging = (REPO / "docs" / "packaging.md").read_text(encoding="utf-8")

  # Checkout files live outside the port directory and therefore do not
  # contribute to vcpkg's ABI hash. The supported command must not restore a
  # stale package after those files change.
  assert "--binarysource=clear" in packaging


def test_conan_recipe_declares_header_library():
  recipe = (REPO / "conanfile.py").read_text(encoding="utf-8")

  assert 'package_type = "header-library"' in recipe
  # Header-only packages must not vary by compiler or build type.
  assert "self.info.clear()" in recipe
  assert 'set_property("cmake_target_name", "tess::tess")' in recipe


def test_release_package_tools_and_consumer_are_pinned():
  lock = json.loads((REPO / "ci" / "tools.lock.json").read_text())

  assert lock["conan"]["version"] == "2.31.1"
  assert re.fullmatch(r"[0-9a-f]{64}", lock["conan"]["sha256"])
  assert (REPO / "test_package" / "conanfile.py").is_file()
  assert (REPO / "test_package" / "CMakeLists.txt").is_file()
  assert (REPO / "test_package" / "main.cc").is_file()


def test_recipes_are_listed_in_the_packaging_document():
  packaging = (REPO / "docs" / "packaging.md").read_text(encoding="utf-8")

  # The document previously said no recipe existed; it must not still
  # say that now that both are in the tree.
  assert "conanfile.py" in packaging
  assert "ports/tess" in packaging


def test_conan_consumers_load_the_native_cmake_package():
  recipe = (REPO / "conanfile.py").read_text(encoding="utf-8")
  consumer = (REPO / "test_package" / "CMakeLists.txt").read_text(
    encoding="utf-8"
  )
  test_recipe = (REPO / "test_package" / "conanfile.py").read_text(
    encoding="utf-8"
  )

  # A CMakeDeps-generated config would drop the C++20 usage requirement
  # and the native version-selection rules.
  assert 'set_property("cmake_find_mode", "none")' in recipe
  assert 'os.path.join("lib", "cmake", "tess")' in recipe
  # The consumer proves both: an older per-target standard, an exact
  # versioned lookup, and an expected version supplied from outside.
  assert "CXX_STANDARD 17" in consumer
  assert "${expected_numeric} EXACT CONFIG REQUIRED" in consumer
  assert 'os.environ.get("TESS_EXPECTED_VERSION"' in test_recipe
  assert "tested_reference_str.split" not in test_recipe


def test_release_conan_install_is_hash_locked():
  workflow = (REPO / ".github" / "workflows" / "ci.yml").read_text(
    encoding="utf-8"
  )
  job = workflow.split("\n  release-packages:\n", 1)[1]
  job = re.split(r"\n  [a-z0-9-]+:\n", job, maxsplit=1)[0]
  lock = (REPO / "ci" / "conan-requirements.txt").read_text(encoding="utf-8")

  assert 'python-version: "3.12"' in job
  assert '"$PYTHON" -m venv "$RUNNER_TEMP/conan-venv"' in job
  assert "--require-hashes \\\n            --only-binary :all:" in job
  assert "-r ci/conan-requirements.txt" in job
  assert '"$venv/python" -m pip install --no-deps "$wheel"' in job
  assert '"$venv/python" -m pip check' in job
  # Nothing later falls back to a conan or pip from the runner image.
  assert "python3 -m pip" not in job
  assert '"$conan" create .' in job
  assert "\n          conan " not in job
  assert "TESS_EXPECTED_VERSION: ${{ inputs.expected_version }}" in job
  requirements = re.findall(r"^([A-Za-z0-9_.-]+)==\S+ \\$", lock, re.M)
  assert requirements, "the lock pins nothing"
  assert "conan" not in requirements
  for block in re.split(r"\n(?=[A-Za-z0-9_.-]+==)", lock.split("\n", 1)[1]):
    if "==" in block.split("\n", 1)[0]:
      assert "--hash=sha256:" in block, block
