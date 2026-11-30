#!/usr/bin/env python3
"""Compare the test targets CMake registers with what CTest discovered.

The test catalogue (`tests/agents.d/`) mirrors the CMake registrations, so
it still matches when a target builds but contributes no runnable test: a
discovery that finds zero cases, a target left unbuilt (CTest then lists a
`<target>_NOT_BUILT` placeholder), or a registration dropped by an option.
This check reads CTest's own inventory of a configured, built tree and
fails unless every expected target is present in it.

Only runnable records count: enabled, with a command. A target counts as
discovered when such a record carries the label `target:<name>`, is named
`<name>`, or runs an executable named `<name>`. `--require-label` is
stricter and accepts only the label, and the selection options inventory
exactly the tests a filtered `ctest` invocation would run.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

import git_hooks

REPO_ROOT = Path(__file__).resolve().parents[1]
NOT_BUILT_SUFFIX = "_NOT_BUILT"

# Registered targets that the dev preset deliberately does not run, each
# with the reason. An entry whose target is no longer registered fails the
# check, so this list cannot outlive what it excuses.
CATALOGUE_EXEMPTIONS = {
  "tess_grid_benchmark_data_test": (
    "needs TESS_ENABLE_GRID_BENCHMARK_DATA and the external grid corpus"
  ),
  "tess_no_exceptions_test": (
    "needs TESS_BUILD_NO_EXCEPTIONS_TESTING; the exception-free jobs run it"
  ),
  "tess_no_exceptions_consumer_contract_test": (
    "needs TESS_BUILD_NO_EXCEPTIONS_TESTING; the exception-free jobs run it"
  ),
  "tess_world_archive_fuzzer": (
    "needs TESS_BUILD_FUZZING and Clang libFuzzer; the fuzz job runs it"
  ),
}


class InventoryError(ValueError):
  """The input is not a CTest json-v1 inventory."""


def repository_cmake_text(root: Path = REPO_ROOT) -> str:
  """The CMake sources the test catalogue is derived from."""
  return "".join(
    (root / path).read_text(encoding="utf-8", errors="ignore")
    for path in ("CMakeLists.txt", "tests/CMakeLists.txt")
  )


def catalogue_expectation(
  cmake_text: str, exemptions: dict[str, str]
) -> tuple[set[str], list[str]]:
  """Expected targets and any exemption that no longer excuses one."""
  registered = set(git_hooks.extract_cmake_test_targets(cmake_text))
  issues = [
    f"{name}: exempted but no longer registered in CMake"
    for name in sorted(set(exemptions) - registered)
  ]
  return registered - set(exemptions), issues


def _labels(test: dict) -> set[str]:
  labels: set[str] = set()
  for prop in test.get("properties", []):
    if prop.get("name") != "LABELS":
      continue
    values = prop.get("value", [])
    if isinstance(values, str):
      values = [values]
    for value in values:
      labels.update(part for part in value.split(";") if part)
  return labels


def _runnable(test: dict) -> bool:
  name = str(test.get("name", ""))
  command = test.get("command")
  disabled = any(
    prop.get("name") == "DISABLED" and prop.get("value") is True
    for prop in test.get("properties", [])
  )
  return (
    bool(name)
    and not name.endswith(NOT_BUILT_SUFFIX)
    and isinstance(command, list)
    and bool(command)
    and not disabled
  )


def _tests(payload: object) -> list[dict]:
  if not isinstance(payload, dict) or not isinstance(
    payload.get("tests"), list
  ):
    raise InventoryError("not a CTest json-v1 inventory")
  return [test for test in payload["tests"] if isinstance(test, dict)]


def discovered_targets(payload: object) -> set[str]:
  """Names a real (built and discovered) test provides."""
  found: set[str] = set()
  for test in filter(_runnable, _tests(payload)):
    found.add(str(test["name"]))
    found |= _target_labels(test)
    executable = Path(str(test["command"][0])).name
    found.add(executable.removesuffix(".exe"))
  return found


def _target_labels(test: dict) -> set[str]:
  return {
    label.removeprefix("target:")
    for label in _labels(test)
    if label.startswith("target:")
  }


def label_issues(payload: object, required: set[str]) -> list[str]:
  """Targets no runnable record names through its `target:` label."""
  labelled: set[str] = set()
  for test in filter(_runnable, _tests(payload)):
    labelled |= _target_labels(test)
  return [
    f"{name}: no runnable test carries label target:{name}"
    for name in sorted(required - labelled)
  ]


def inventory_issues(payload: object, expected: set[str]) -> list[str]:
  tests = _tests(payload)
  if not tests:
    return ["CTest discovered no tests"]
  found = discovered_targets(payload)
  placeholders = {
    str(test.get("name", "")).removesuffix(NOT_BUILT_SUFFIX)
    for test in tests
    if str(test.get("name", "")).endswith(NOT_BUILT_SUFFIX)
  }
  issues = []
  for name in sorted(expected - found):
    issue = f"{name}: expected but not discovered by CTest"
    if name in placeholders:
      issue += " (the target was not built)"
    issues.append(issue)
  return issues


def _load(args: argparse.Namespace) -> object:
  if args.json is not None:
    text = args.json.read_text(encoding="utf-8")
  else:
    command = ["ctest", "--test-dir", str(args.ctest_dir),
               "--show-only=json-v1"]
    for flag, value in (("-C", args.config), ("-L", args.label_regex),
                        ("-R", args.regex), ("-E", args.exclude_regex)):
      if value:
        command += [flag, value]
    text = subprocess.run(
      command, capture_output=True, text=True, check=True
    ).stdout
  try:
    return json.loads(text)
  except json.JSONDecodeError as error:
    raise InventoryError("not a CTest json-v1 inventory") from error


def main(argv: list[str] | None = None) -> int:
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  source = parser.add_mutually_exclusive_group(required=True)
  source.add_argument("--json", type=Path,
                      help="saved `ctest --show-only=json-v1` output")
  source.add_argument("--ctest-dir", type=Path,
                      help="build tree to ask CTest about")
  parser.add_argument("--config", help="configuration for multi-config trees")
  parser.add_argument("--catalogue", action="store_true",
                      help="expect every catalogued CMake test target")
  parser.add_argument("--require", action="append", default=[],
                      metavar="NAME", help="also expect this target")
  parser.add_argument("--require-label", action="append", default=[],
                      metavar="NAME",
                      help="expect a runnable test labelled target:NAME")
  for option, flag in (("--label-regex", "-L"), ("--regex", "-R"),
                       ("--exclude-regex", "-E")):
    parser.add_argument(option, help=f"select tests as ctest {flag} does")
  args = parser.parse_args(argv)

  if not (args.catalogue or args.require or args.require_label):
    print("error: give --catalogue, --require or --require-label",
          file=sys.stderr)
    return 2
  if args.json is not None and (
    args.label_regex or args.regex or args.exclude_regex
  ):
    print("error: selection options need --ctest-dir", file=sys.stderr)
    return 2
  expected = set(args.require)
  issues: list[str] = []
  if args.catalogue:
    catalogued, issues = catalogue_expectation(
      repository_cmake_text(), CATALOGUE_EXEMPTIONS
    )
    expected |= catalogued
  try:
    payload = _load(args)
    issues += inventory_issues(payload, expected)
    issues += label_issues(payload, set(args.require_label))
  except InventoryError as error:
    print(f"error: {error}", file=sys.stderr)
    return 2
  if issues:
    print("\n".join(issues), file=sys.stderr)
    return 1
  count = len(expected | set(args.require_label))
  print(f"{count} expected targets discovered")
  return 0


if __name__ == "__main__":
  raise SystemExit(main())
