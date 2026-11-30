"""Tests for the expected-versus-discovered CTest inventory check."""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "check_ctest_inventory.py"
sys.path.insert(0, str(ROOT / "tools"))

import check_ctest_inventory as inventory  # noqa: E402


def _test(name, *, labels=None, command=None):
  test = {"name": name, "properties": []}
  if labels is not None:
    test["properties"].append({"name": "LABELS", "value": labels})
  if command is not None:
    test["command"] = command
  return test


def _payload(*tests):
  return {"kind": "ctestInfo", "version": {"major": 1}, "tests": list(tests)}


def test_targets_are_discovered_from_labels_names_and_commands():
  payload = _payload(
    # CMake 3.x joins discovered labels into one ;-separated string.
    _test("TessPath.Finds", labels=["target:tess_path_test;subsystem:path"],
          command=["/b/tess_path_test"]),
    _test("TessArea.Builds", labels=["target:tess_area_test", "x:y"],
          command=["/b/tess_area_test"]),
    _test("tess_installed_headers_file_set", command=["cmake", "-P", "x"]),
    _test("TessCounterGoldenProbe",
          command=["/build/tests/tess_counter_golden_probe.exe", "out"]),
  )

  assert inventory.discovered_targets(payload) == {
    "tess_path_test",
    "tess_area_test",
    "tess_installed_headers_file_set",
    "TessPath.Finds",
    "TessArea.Builds",
    "TessCounterGoldenProbe",
    "tess_counter_golden_probe",
    "cmake",
  }


def test_a_not_built_placeholder_does_not_count_as_discovered():
  payload = _payload(_test("tess_path_test_NOT_BUILT"))

  assert inventory.discovered_targets(payload) == set()
  issues = inventory.inventory_issues(payload, {"tess_path_test"})
  assert issues == [
    "tess_path_test: expected but not discovered by CTest"
    " (the target was not built)"
  ]


def test_a_target_that_discovers_no_cases_is_reported():
  # The catalogue still names the target, but every case dropped out of
  # discovery (for example a source compiled to an empty test list).
  payload = _payload(_test("TessArea.Builds", labels=["target:tess_area_test"],
                           command=["/b/tess_area_test"]))

  issues = inventory.inventory_issues(
    payload, {"tess_area_test", "tess_path_test"}
  )
  assert issues == ["tess_path_test: expected but not discovered by CTest"]


def test_an_empty_inventory_fails_even_with_nothing_expected():
  assert inventory.inventory_issues(_payload(), set()) == [
    "CTest discovered no tests"
  ]


def test_catalogue_expectation_subtracts_only_reasoned_exemptions():
  cmake_text = """
add_executable(tess_path_test tess_path_test.cc)
add_executable(
  tess_world_archive_fuzzer
  tests/fuzz/tess_world_archive_fuzzer.cc
)
add_test(NAME tess_package_version_selection COMMAND cmake)
"""
  exemptions = {"tess_world_archive_fuzzer": "opt-in libFuzzer build"}

  expected, issues = inventory.catalogue_expectation(cmake_text, exemptions)

  assert expected == {"tess_path_test", "tess_package_version_selection"}
  assert issues == []


def test_a_stale_exemption_is_an_issue():
  expected, issues = inventory.catalogue_expectation(
    "add_executable(tess_path_test x.cc)\n",
    {"tess_removed_test": "was opt-in"},
  )

  assert expected == {"tess_path_test"}
  assert issues == [
    "tess_removed_test: exempted but no longer registered in CMake"
  ]


def test_every_repository_exemption_names_a_registered_target():
  cmake_text = inventory.repository_cmake_text()
  _, issues = inventory.catalogue_expectation(
    cmake_text, inventory.CATALOGUE_EXEMPTIONS
  )

  assert issues == []
  reasons = inventory.CATALOGUE_EXEMPTIONS.values()
  assert all(reason.strip() for reason in reasons)


def _run(tmp_path, payload, *args):
  path = tmp_path / "ctest.json"
  path.write_text(json.dumps(payload), encoding="utf-8")
  return subprocess.run(
    (sys.executable, str(TOOL), "--json", str(path), *args),
    capture_output=True,
    text=True,
    check=False,
  )


def test_cli_require_passes_when_every_named_target_is_present(tmp_path):
  payload = _payload(
    _test("TessProperty.Sweeps", labels=["target:tess_property_test"],
          command=["/b/tess_property_test"]),
  )

  result = _run(tmp_path, payload, "--require", "tess_property_test")

  assert result.returncode == 0, result.stderr
  assert "1 expected targets discovered" in result.stdout


def test_cli_require_fails_on_a_missing_target(tmp_path):
  payload = _payload(
    _test("TessProperty.Sweeps", labels=["target:tess_property_test"],
          command=["/b/tess_property_test"]),
    _test("tess_dirty_property_test_NOT_BUILT"),
  )

  result = _run(
    tmp_path, payload,
    "--require", "tess_property_test",
    "--require", "tess_dirty_property_test",
  )

  assert result.returncode == 1
  assert "tess_dirty_property_test: expected but not discovered" in (
    result.stderr
  )


def test_cli_needs_an_expectation(tmp_path):
  result = _run(tmp_path, _payload(_test("a", labels=["target:a"],
                                         command=["/b/a"])))

  assert result.returncode == 2
  assert "--catalogue, --require or --require-label" in result.stderr


@pytest.mark.parametrize("text", ["", "{", "[]", '{"tests": 3}'])
def test_cli_rejects_a_malformed_inventory(tmp_path, text):
  path = tmp_path / "ctest.json"
  path.write_text(text, encoding="utf-8")

  result = subprocess.run(
    (sys.executable, str(TOOL), "--json", str(path), "--require", "a"),
    capture_output=True,
    text=True,
    check=False,
  )

  assert result.returncode == 2
  assert "not a CTest json-v1 inventory" in result.stderr


def test_a_disabled_record_does_not_count_as_discovered():
  disabled = _test(
    "TessPath.Finds",
    labels=["target:tess_path_test"],
    command=["/build/tests/tess_path_test"],
  )
  disabled["properties"].append({"name": "DISABLED", "value": True})

  assert inventory.discovered_targets(_payload(disabled)) == set()


def test_a_record_without_a_command_does_not_count_as_discovered():
  payload = _payload(
    _test("TessPath.Finds", labels=["target:tess_path_test"]),
    _test("TessArea.Builds", labels=["target:tess_area_test"], command=[]),
  )

  assert inventory.discovered_targets(payload) == set()


def test_a_label_requirement_ignores_name_and_command_matches():
  payload = _payload(
    _test("TessArea.Builds", labels=["target:tess_area_test"],
          command=["/b/tess_area_test"]),
    # Lost its target label; the name and executable still match.
    _test("tess_path_test", labels=["subsystem:path"],
          command=["/b/tess_path_test"]),
  )

  assert inventory.label_issues(
    payload, {"tess_area_test", "tess_path_test"}
  ) == ["tess_path_test: no runnable test carries label target:tess_path_test"]


def _ctest_tree(tmp_path, labels):
  source = tmp_path / "src"
  source.mkdir()
  lines = [
    "cmake_minimum_required(VERSION 3.25)",
    "project(inventory LANGUAGES NONE)",
    "enable_testing()",
  ]
  for name, label in labels.items():
    lines.append(f'add_test(NAME {name} COMMAND "${{CMAKE_COMMAND}}" -E true)')
    if label:
      lines.append(f'set_tests_properties({name} PROPERTIES LABELS "{label}")')
  (source / "CMakeLists.txt").write_text("\n".join(lines) + "\n")
  build = tmp_path / "build"
  subprocess.run(
    ("cmake", "-S", str(source), "-B", str(build)),
    check=True, capture_output=True,
  )
  return build


SUITES = ("p_test", "q_test", "c_test", "d_test")
SUITE_LABELS = "(^|;)target:(p|q|c|d)_test(;|$)"


def _run_tree(build, *args):
  return subprocess.run(
    (sys.executable, str(TOOL), "--ctest-dir", str(build),
     "--label-regex", SUITE_LABELS, *args),
    capture_output=True, text=True, check=False,
  )


def test_filtered_inventory_finds_every_selected_suite(tmp_path):
  build = _ctest_tree(
    tmp_path, {f"{name}.case": f"target:{name}" for name in SUITES}
  )

  require = [arg for name in SUITES for arg in ("--require-label", name)]
  result = _run_tree(build, *require)

  assert result.returncode == 0, result.stderr


def test_filtered_inventory_fails_when_one_suite_loses_its_label(tmp_path):
  # The other three suites still select and run; only the inventory of the
  # actual selection notices the fourth dropped out.
  labels = {f"{name}.case": f"target:{name}" for name in SUITES}
  labels["d_test.case"] = "subsystem:d"
  build = _ctest_tree(tmp_path, labels)

  require = [arg for name in SUITES for arg in ("--require-label", name)]
  result = _run_tree(build, *require)

  assert result.returncode == 1
  assert result.stderr.strip() == (
    "d_test: no runnable test carries label target:d_test"
  )
