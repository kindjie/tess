#!/usr/bin/env python3
"""Summarize repeated Google Benchmark JSON runs for threshold calibration.

Each row names the metric it summarizes and the policy behind its
suggested ceiling: the maximum observed sample times (1 + headroom),
raised to an absolute floor. With `--thresholds-dir`, each benchmark is
summarized on the metric its manifest gates (real time for real-time
ceilings, CPU time otherwise); without it, on `--metric`. The defaults
are a starting point; `--headroom 1.0 --floor-ns 25` reproduces the
recorded CI calibration policy.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import statistics
import sys
from pathlib import Path
from typing import Any

import benchmark_thresholds


class ToolError(Exception):
  """Input error that should be reported without a traceback."""


def main(argv: list[str] | None = None) -> int:
  parser = argparse.ArgumentParser()
  parser.add_argument("results", nargs="+", type=Path)
  parser.add_argument(
      "--headroom",
      default=0.50,
      type=float,
      help="Fractional headroom to add to the maximum observed sample.",
  )
  parser.add_argument(
      "--floor-ns",
      default=0.0,
      type=float,
      help="Absolute floor for a suggested ceiling, in nanoseconds.",
  )
  parser.add_argument(
      "--metric",
      choices=("cpu_time", "real_time"),
      default="cpu_time",
      help="Metric for benchmarks without a manifest entry.",
  )
  parser.add_argument(
      "--thresholds-dir",
      type=Path,
      help="Summarize each benchmark on the metric its manifest gates.",
  )
  args = parser.parse_args(argv)

  grouped: dict[str, list[float]] = {}
  metrics: dict[str, str] = {}
  try:
    for option, value in (("--headroom", args.headroom),
                          ("--floor-ns", args.floor_ns)):
      if not (math.isfinite(value) and value >= 0.0):
        raise ToolError(f"{option} must be finite and non-negative")
    if args.thresholds_dir is not None:
      metrics = benchmark_thresholds.load_threshold_metrics(
          args.thresholds_dir
      )
    for path in args.results:
      collect_times(path, grouped, metrics, args.metric)
  except (ToolError, benchmark_thresholds.ToolError) as error:
    print(f"benchmark_baseline_summary: {error}", file=sys.stderr)
    return 1
  policy = f"max x {1.0 + args.headroom:.2f}, floor {args.floor_ns:g} ns"

  writer = csv.writer(sys.stdout, lineterminator="\n")
  writer.writerow(
      [
          "benchmark",
          "metric",
          "samples",
          "median_ns",
          "max_ns",
          "cv",
          "policy",
          "suggested_max_ns",
      ]
  )
  for name in sorted(grouped):
    samples = grouped[name]
    median = statistics.median(samples)
    maximum = max(samples)
    mean = statistics.fmean(samples)
    stddev = statistics.pstdev(samples) if len(samples) > 1 else 0.0
    cv = stddev / mean if mean else 0.0
    suggested = math.ceil(
        max(maximum * (1.0 + args.headroom), args.floor_ns)
    )
    writer.writerow(
        [
            name,
            metrics.get(name, args.metric),
            len(samples),
            f"{median:.3f}",
            f"{maximum:.3f}",
            f"{cv:.4f}",
            policy,
            suggested,
        ]
    )

  return 0


def collect_times(
    path: Path,
    grouped: dict[str, list[float]],
    metrics: dict[str, str],
    default_metric: str,
) -> None:
  data = load_json(path)
  for benchmark in data.get("benchmarks", []):
    name = benchmark.get("name")
    if not isinstance(name, str):
      continue
    # Repetition aggregates (mean/median/stddev/cv/...) are derived values;
    # only raw repetition samples feed the calibration statistics.
    if benchmark.get("run_type") == "aggregate":
      continue

    value = benchmark.get(metrics.get(name, default_metric))
    unit = benchmark.get("time_unit")
    if value is None or unit is None:
      continue

    grouped.setdefault(name, []).append(to_nanoseconds(float(value), str(unit)))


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
