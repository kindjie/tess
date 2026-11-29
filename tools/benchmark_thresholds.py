#!/usr/bin/env python3
"""Check Google Benchmark JSON output against optional thresholds.

Before any limit is compared, every benchmark in the results must carry
exactly the requested number of successful repetitions: one iteration
row per repetition index from 0 to N-1, each declaring N repetitions, a
finite positive time, and neither error nor skip status. The gated value
is the requested aggregate recomputed from those rows; a reported
aggregate that disagrees with them fails the check, so an aggregate
cannot stand in for readings that never succeeded.
"""

from __future__ import annotations

import argparse
import json
import math
import statistics
import sys
from pathlib import Path
from typing import Any


class ToolError(Exception):
  """Input error that should be reported without a traceback."""


# Keys permitted in a per-benchmark thresholds entry: the two gate limits
# plus the annotation keys used across bench/thresholds/*.json. A typo in
# a limit key (for example `max_cpu_tim_ns`) must fail loudly instead of
# silently disabling the gate.
# Aggregates a ceiling can be judged on, recomputed from the raw rows.
AGGREGATES = {"median": statistics.median, "mean": statistics.fmean}

# Relative disagreement tolerated between a reported aggregate and the
# same aggregate recomputed from its rows. The pinned reporter prints
# full double precision, so this only absorbs rescaling round-off.
AGGREGATE_TOLERANCE = 1e-9

ALLOWED_LIMIT_KEYS = frozenset(
    {
        "max_real_time_ns",
        "max_cpu_time_ns",
        "comment",
        "comment_ref",
        "gating",
        "note",
    }
)


def main(argv: list[str] | None = None) -> int:
  parser = argparse.ArgumentParser()
  parser.add_argument("--results", required=True, type=Path)
  parser.add_argument("--thresholds", required=True, type=Path)
  parser.add_argument(
      "--aggregate",
      default="median",
      choices=sorted(AGGREGATES),
      help=(
          "Aggregate to gate on when --benchmark_repetitions output is "
          "present (default: median)."
      ),
  )
  parser.add_argument(
      "--repetitions",
      required=True,
      type=int,
      help=(
          "Successful repetitions each benchmark must report (the "
          "--benchmark_repetitions value the results were produced with)."
      ),
  )
  parser.add_argument(
      "--allow-missing-result",
      action="append",
      default=[],
      help=(
          "Threshold name expected to be absent because its optional "
          "benchmark provider is disabled; repeat for multiple names."
      ),
  )
  args = parser.parse_args(argv)

  try:
    if args.repetitions < 1:
      raise ToolError("--repetitions must be at least 1")
    results = load_json(args.results)
    thresholds = load_json(args.thresholds)
    result_entries = results.get("benchmarks")
    if not isinstance(result_entries, list):
      raise ToolError("results 'benchmarks' must be a JSON array")
    if not result_entries:
      raise ToolError("no benchmark results")
    threshold_by_name = thresholds.get("benchmarks")
    if not isinstance(threshold_by_name, dict):
      raise ToolError("thresholds 'benchmarks' must be a JSON object")
    grouped = group_benchmarks(result_entries)
    result_by_name = select_benchmarks(result_entries, args.aggregate)
  except ToolError as error:
    print(f"benchmark_thresholds: {error}", file=sys.stderr)
    return 1

  failures: list[str] = []
  result_names = set(result_by_name)
  threshold_names = set(threshold_by_name)
  allowed_missing = set(args.allow_missing_result)
  failures.extend(
      f"{name}: unknown allowed-missing threshold"
      for name in sorted(allowed_missing - threshold_names)
  )
  failures.extend(
      f"{name}: missing benchmark result"
      for name in sorted(threshold_names - result_names - allowed_missing)
  )
  failures.extend(
      f"{name}: missing threshold entry"
      for name in sorted(result_names - threshold_names)
  )

  valid_thresholds: set[str] = set()
  for name in sorted(threshold_names):
    limits = threshold_by_name[name]
    if not isinstance(limits, dict):
      failures.append(f"{name}: threshold entry must be a JSON object")
      continue
    entry_failures = validate_limit_entry(name, limits)
    failures.extend(entry_failures)
    if not entry_failures:
      valid_thresholds.add(name)

  for name in sorted(result_names & threshold_names):
    limits = threshold_by_name[name]
    if name not in valid_thresholds:
      continue
    gated_fields = [
        field
        for field in ("real_time", "cpu_time")
        if limits.get(f"max_{field}_ns") is not None
    ]
    # An informational entry still has to have run successfully; wall
    # time is the field every successful reading carries.
    fields = gated_fields or ["real_time"]
    reading_failures, readings = validate_readings(
        name, grouped[name], args.repetitions, fields
    )
    if not reading_failures:
      reading_failures = check_reported_aggregate(
          name, result_by_name[name], readings, args.aggregate
      )
    failures.extend(reading_failures)
    if reading_failures or limits.get("gating") is False:
      continue
    for field in gated_fields:
      gated = AGGREGATES[args.aggregate](readings[field])
      failures.extend(check_limit(name, gated, limits, field))

  if failures:
    print("\n".join(failures), file=sys.stderr)
    return 1
  return 0


def load_json(path: Path) -> dict[str, Any]:
  try:
    with path.open(encoding="utf-8") as file:
      data = json.load(file)
  except OSError as error:
    raise ToolError(f"{path}: cannot read file: {error}") from error
  except json.JSONDecodeError as error:
    raise ToolError(f"{path}: malformed JSON: {error}") from error
  if not isinstance(data, dict):
    raise ToolError(f"{path} must contain a JSON object")
  return data


def load_threshold_metrics(thresholds_dir: Path) -> dict[str, str]:
  """Map benchmark names to the metric their family is judged on.

  A benchmark with a real-time ceiling (the parallel pool suite and the
  manually timed cache benchmarks) is judged on real time everywhere it
  is analysed, not only by the gate: the parallel families set
  `max_cpu_time_ns` to null on purpose, because pool work happens on
  worker threads and the dispatching thread's CPU time understates the
  operation. Everything else, including ungated lab registrations with
  no manifest entry at all, defaults to CPU time.

  Shared by the gate's siblings — the paired sentinel confirmation, the
  change-point detector and the trend renderer — so an alert, its
  confirmation command and the published series cannot disagree about
  which number they mean.

  Fails closed on an input that names nothing. An empty or misshapen
  manifest set would otherwise return an empty map, and every caller
  would silently fall back to CPU time for the whole suite — the
  defect this function exists to remove, reintroduced quietly.
  """
  metrics: dict[str, str] = {}
  for manifest in sorted(thresholds_dir.glob("*.json")):
    entries = load_json(manifest)
    for name, entry in entries.get("benchmarks", {}).items():
      if not isinstance(entry, dict):
        continue
      if entry.get("max_real_time_ns") is not None:
        metrics[str(name)] = "real_time"
      else:
        metrics[str(name)] = "cpu_time"
  if not metrics:
    raise ToolError(
        f"{thresholds_dir} names no benchmark thresholds; refusing to "
        "default the suite to CPU time"
    )
  return metrics


def base_name(benchmark: dict[str, Any]) -> str:
  # Repetition entries and their aggregates share `run_name`; aggregate
  # entries suffix `name` (for example `_median`), so `run_name` is the
  # stable threshold key.
  name = benchmark.get("run_name", benchmark.get("name"))
  if not isinstance(name, str):
    raise ToolError("benchmark entry without a usable name")
  return name


def group_benchmarks(
    benchmarks: list[dict[str, Any]],
) -> dict[str, list[dict[str, Any]]]:
  grouped: dict[str, list[dict[str, Any]]] = {}
  for benchmark in benchmarks:
    if not isinstance(benchmark, dict):
      raise ToolError("results 'benchmarks' entries must be JSON objects")
    grouped.setdefault(base_name(benchmark), []).append(benchmark)
  return grouped


def row_status_problem(benchmark: dict[str, Any]) -> str | None:
  """Why a row is not a measurement, or None when it is one.

  The pinned Google Benchmark JSON reporter writes a SkipWithError row
  as `error_occurred: true` with `error_message`, and a SkipWithMessage
  row as `skipped: true` with `skip_message`. Either marker, in either
  form, disqualifies the row, whatever time it carries.
  """
  if benchmark.get("error_occurred") not in (None, False) or (
      "error_message" in benchmark
  ):
    message = benchmark.get("error_message")
    return f"reported an error: {message if message else 'no message'}"
  if benchmark.get("skipped") not in (None, False) or (
      "skip_message" in benchmark
  ):
    message = benchmark.get("skip_message")
    return f"was skipped: {message if message else 'no message'}"
  return None


def validate_readings(
    name: str,
    entries: list[dict[str, Any]],
    repetitions: int,
    fields: list[str],
) -> tuple[list[str], dict[str, list[float]]]:
  """Validate the raw rows; return failures and per-field readings in ns.

  Google Benchmark computes an aggregate over whichever repetitions
  succeeded, so the raw rows are checked themselves. Every row must have
  measurement status. The iteration rows must declare `repetitions`
  repetitions, carry the distinct indices 0 to `repetitions`-1, share one
  supported time unit, and hold a finite positive value for every judged
  field.
  """
  for benchmark in entries:
    problem = row_status_problem(benchmark)
    if problem is not None:
      return [f"{name}: repetition {problem}"], {}
  raw = [entry for entry in entries if entry.get("run_type") != "aggregate"]
  if len(raw) != repetitions:
    return [
        f"{name}: {len(raw)} successful repetition(s), expected {repetitions}"
    ], {}
  for entry in entries:
    declared = entry.get("repetitions")
    if isinstance(declared, bool) or declared != repetitions:
      return [
          f"{name}: row declares repetitions {declared!r}, expected "
          f"{repetitions}"
      ], {}
  if any(entry.get("run_type") != "iteration" for entry in raw):
    return [f"{name}: repetition rows must have run_type 'iteration'"], {}
  indices = [entry.get("repetition_index") for entry in raw]
  if any(
      isinstance(index, bool) or not isinstance(index, int)
      for index in indices
  ) or sorted(indices) != list(range(repetitions)):
    return [
        f"{name}: repetition indices {indices!r} are not the distinct "
        f"values 0 to {repetitions - 1}"
    ], {}
  units = {str(entry.get("time_unit")) for entry in entries}
  if len(units) != 1:
    return [f"{name}: repetitions mix time units {sorted(units)}"], {}
  unit = units.pop()
  try:
    to_nanoseconds(1.0, unit)
  except ValueError:
    return [f"{name}: unsupported time_unit {unit!r}"], {}
  readings: dict[str, list[float]] = {field: [] for field in fields}
  for entry in raw:
    for field in fields:
      if not is_positive_time(entry.get(field)):
        return [f"{name}: {field} must be a finite positive number"], {}
      readings[field].append(to_nanoseconds(float(entry[field]), unit))
  return [], readings


def check_reported_aggregate(
    name: str,
    selected: dict[str, Any],
    readings: dict[str, list[float]],
    aggregate: str,
) -> list[str]:
  """Fail when a reported aggregate disagrees with its own rows."""
  if selected.get("run_type") != "aggregate":
    return []
  for field, values in readings.items():
    reported = selected.get(field)
    if not is_positive_time(reported):
      return [f"{name}: reported {aggregate} {field} is not a positive time"]
    reported_ns = to_nanoseconds(float(reported), str(selected["time_unit"]))
    computed = AGGREGATES[aggregate](values)
    if not math.isclose(
        reported_ns, computed, rel_tol=AGGREGATE_TOLERANCE, abs_tol=0.0
    ):
      return [
          f"{name}: reported {aggregate} {field} {reported_ns:.3f} ns "
          f"disagrees with its repetitions' {computed:.3f} ns"
      ]
  return []


def is_positive_time(value: Any) -> bool:
  if isinstance(value, bool):
    return False
  try:
    number = float(value)
  except (OverflowError, TypeError, ValueError):
    return False
  return math.isfinite(number) and number > 0


def select_benchmarks(
    benchmarks: list[dict[str, Any]], aggregate: str
) -> dict[str, dict[str, Any]]:
  grouped = group_benchmarks(benchmarks)

  selected: dict[str, dict[str, Any]] = {}
  for name, entries in grouped.items():
    aggregates = [
        entry for entry in entries if entry.get("run_type") == "aggregate"
    ]
    if aggregates:
      matches = [
          entry
          for entry in aggregates
          if entry.get("aggregate_name") == aggregate
      ]
      if not matches:
        raise ToolError(
            f"{name}: repetition output has no '{aggregate}' aggregate"
        )
      if len(matches) > 1:
        raise ToolError(f"{name}: duplicate '{aggregate}' aggregate entries")
      selected[name] = matches[0]
      continue
    if len(entries) > 1:
      raise ToolError(
          f"{name}: duplicate benchmark entries without aggregates; "
          "results are ambiguous"
      )
    selected[name] = entries[0]
  return selected


def check_limit_keys(name: str, limits: dict[str, Any]) -> list[str]:
  unknown = sorted(set(limits) - ALLOWED_LIMIT_KEYS)
  return [
      f"{name}: unknown limit key '{key}' "
      f"(allowed: {', '.join(sorted(ALLOWED_LIMIT_KEYS))})"
      for key in unknown
  ]


def validate_limit_entry(
  name: str, limits: dict[str, Any]
) -> list[str]:
  failures = check_limit_keys(name, limits)
  if failures:
    return failures
  gating = limits.get("gating", True)
  if not isinstance(gating, bool):
    return [f"{name}: gating must be true or false"]
  enabled_limits = [
    key
    for key in ("max_real_time_ns", "max_cpu_time_ns")
    if limits.get(key) is not None
  ]
  if not gating:
    if enabled_limits:
      return [
        f"{name}: gating=false conflicts with enabled time limits"
      ]
    return []
  if not enabled_limits:
    return [
      f"{name}: no enabled time limit; set gating=false for an "
      "intentional informational entry"
    ]
  return []


def check_limit(
    name: str,
    value_ns: float,
    limits: dict[str, Any],
    field: str,
) -> list[str]:
  """Compare a validated reading in nanoseconds with its ceiling."""
  limit = limits.get(f"max_{field}_ns")
  if limit is None:
    return []
  if isinstance(limit, bool):
    return [f"{name}: max_{field}_ns must be numeric"]
  try:
    limit_number = float(limit)
  except (OverflowError, TypeError, ValueError):
    return [f"{name}: max_{field}_ns must be numeric"]
  if not math.isfinite(limit_number) or limit_number < 0:
    return [f"{name}: max_{field}_ns must be a finite non-negative number"]
  if value_ns <= limit_number:
    return []
  return [f"{name}: {field} {value_ns:.3f} ns exceeds {limit} ns"]


def to_nanoseconds(value: float, unit: str) -> float:
  if unit == "ns":
    return value
  if unit == "us":
    return value * 1_000.0
  if unit == "ms":
    return value * 1_000_000.0
  if unit == "s":
    return value * 1_000_000_000.0
  raise ValueError(f"unsupported benchmark time unit: {unit}")


if __name__ == "__main__":
  raise SystemExit(main())
