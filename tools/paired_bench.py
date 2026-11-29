#!/usr/bin/env python3
"""Run sentinel benchmarks paired between a base and a head binary.

The redesign's noise-robust timing comparison (section 4.1): both
binaries run the sentinel set in alternating rounds on the same
machine, and a sentinel flags only when the bootstrap confidence
interval on its median ratio clears a practical-effect threshold and
an absolute materiality floor. Flagged sentinels are re-run once;
only a confirmed flag is a regression. Shadow mode reports without
gating; confirm mode exits nonzero on a confirmed regression and on an
inconclusive run (a configured sentinel that could not be compared, unless
--allow-unregistered declares the registration difference intentional).
"""

from __future__ import annotations

import argparse
import json
import math
import random
import statistics
import subprocess
import sys
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path
from typing import Any

from benchmark_thresholds import ToolError as _ThresholdsError
from benchmark_thresholds import (
  load_threshold_metrics as _load_threshold_metrics,
)
from benchmark_thresholds import row_status_problem as _row_status_problem


class ToolError(RuntimeError):
  """An input or execution failure that must fail the run."""


@dataclass(frozen=True)
class Sentinel:
  """One sentinel benchmark, its metric, and the binaries building it.

  An empty `binaries` set means the definition declares no membership,
  so the sentinel is expected in whichever binary a run compares.
  """

  metric: str
  binaries: frozenset[str] = frozenset()


@dataclass(frozen=True)
class Config:
  """Sentinel definitions, source map, and statistical parameters."""

  sentinels: dict[str, Sentinel]
  source_map: dict[str, Any]
  repetitions: int
  effect_floor: float
  materiality_ns: float
  resamples: int
  confidence: float


@dataclass(frozen=True)
class SentinelResult:
  """The paired comparison for one sentinel in one pass."""

  name: str
  base_median: float
  head_median: float
  delta_relative: float
  ci_low: float
  ci_high: float
  flagged: bool
  base_samples: tuple[float, ...] = ()
  head_samples: tuple[float, ...] = ()


def load_config(path: Path) -> Config:
  """Load and validate the sentinel definition file."""
  try:
    data = json.loads(Path(path).read_text(encoding="utf-8"))
  except json.JSONDecodeError as error:
    raise ToolError(f"{path}: malformed JSON: {error}") from error
  # Shape-check before indexing, so a hand-edited file reports which
  # part is wrong instead of raising AttributeError or TypeError from
  # somewhere in the middle of a comprehension.
  if not isinstance(data, dict):
    raise ToolError(f"{path} must contain a JSON object")
  raw_sentinels = data.get("sentinels")
  if not isinstance(raw_sentinels, dict):
    raise ToolError(f"{path}: 'sentinels' must be an object")
  sentinels = {}
  for name, entry in raw_sentinels.items():
    if not isinstance(entry, dict) or "metric" not in entry:
      raise ToolError(f"{path}: sentinel '{name}' needs a 'metric' field")
    binaries = entry.get("binaries", [])
    if not isinstance(binaries, list) or not all(
      isinstance(binary, str) and binary for binary in binaries
    ):
      raise ToolError(
        f"{path}: sentinel '{name}' 'binaries' must be a list of binary "
        "names"
      )
    sentinels[name] = Sentinel(
      metric=entry["metric"], binaries=frozenset(binaries)
    )
  if not sentinels:
    raise ToolError(f"{path}: sentinel file defines no sentinels")
  parameters = data.get("parameters")
  if not isinstance(parameters, dict):
    raise ToolError(f"{path}: 'parameters' must be an object")

  # Each parameter is fetched and converted individually so a missing or
  # mistyped one names itself. main() catches only ToolError, so a raw
  # KeyError or TypeError from here reaches the operator as a traceback
  # that says nothing about which field of which file to fix.
  def number(key: str, convert: Callable[[Any], float | int]) -> Any:
    if key not in parameters:
      raise ToolError(f"{path}: 'parameters' is missing '{key}'")
    try:
      return convert(parameters[key])
    except (TypeError, ValueError) as error:
      raise ToolError(
        f"{path}: parameter '{key}' is not a number: {parameters[key]!r}"
      ) from error

  config = Config(
    sentinels=sentinels,
    source_map=data.get("source_map", {}),
    repetitions=number("repetitions", int),
    effect_floor=number("effect_floor_relative", float),
    materiality_ns=number("materiality_floor_ns", float),
    resamples=number("bootstrap_resamples", int),
    confidence=number("confidence", float),
  )
  if not (math.isfinite(config.confidence) and 0.0 < config.confidence < 1.0):
    raise ToolError(
      f"{path}: parameter 'confidence' must be finite and strictly "
      f"between 0 and 1, not {config.confidence!r}"
    )
  if config.repetitions < 1 or config.resamples < 1:
    raise ToolError(
      f"{path}: 'repetitions' and 'bootstrap_resamples' must be at least 1"
    )
  for key, value in (
    ("effect_floor_relative", config.effect_floor),
    ("materiality_floor_ns", config.materiality_ns),
  ):
    if not (math.isfinite(value) and value >= 0.0):
      raise ToolError(
        f"{path}: parameter '{key}' must be finite and non-negative"
      )
  return config


def benchmark_filter(names: Sequence[str]) -> str:
  """Return the anchored Google Benchmark filter for the sentinel set."""
  return "^(" + "|".join(names) + ")$"


def parse_results(
  payload: str,
  metrics: Mapping[str, str],
) -> dict[str, float]:
  """Extract each sentinel's configured metric from benchmark JSON.

  Each sentinel must appear as exactly one iteration row with measurement
  status (no error or skip marker in either reporter form) and a finite
  positive time; a duplicate row is refused rather than letting the last
  one win. Aggregate rows are not readings and are ignored.
  """
  unit_to_ns = {"ns": 1.0, "us": 1_000.0, "ms": 1_000_000.0, "s": 1e9}
  try:
    data = json.loads(payload)
    values = {}
    for benchmark in data.get("benchmarks", []):
      name = benchmark["name"]
      if name not in metrics or benchmark.get("run_type") == "aggregate":
        continue
      if name in values:
        raise ToolError(f"benchmark output repeats sentinel {name}")
      problem = _row_status_problem(benchmark)
      if problem is not None:
        raise ToolError(f"benchmark output: sentinel {name} {problem}")
      raw = benchmark[metrics[name]]
      if isinstance(raw, bool):
        raise TypeError(f"{name}: {metrics[name]} is a Boolean")
      value = float(raw) * unit_to_ns[benchmark.get("time_unit", "ns")]
      if not (math.isfinite(value) and value > 0.0):
        raise ToolError(
          f"benchmark output: sentinel {name} has a non-finite or nonpositive "
          f"{metrics[name]}: {raw!r}"
        )
      values[name] = value
  except (
    AttributeError,
    json.JSONDecodeError,
    KeyError,
    OverflowError,
    TypeError,
    ValueError,
  ) as error:
    # AttributeError included deliberately: a payload whose top level is
    # not an object (a truncated write leaves `null`, a bare number, or
    # a list) reaches .get on a non-dict and would otherwise escape as a
    # raw traceback naming no file. Seeded fuzzing found it.
    raise ToolError(f"unparseable benchmark output: {error}") from error
  missing = sorted(set(metrics) - set(values))
  if missing:
    raise ToolError(f"benchmark output missing sentinels: {missing}")
  return values


def list_benchmarks(binary: Path) -> frozenset[str]:
  """Return the benchmark names a binary registers."""
  try:
    result = subprocess.run(
      (str(binary), "--benchmark_list_tests=true"),
      capture_output=True,
      text=True,
      timeout=120,
    )
  except (OSError, subprocess.TimeoutExpired) as error:
    raise ToolError(f"cannot list benchmarks in {binary}: {error}") from error
  if result.returncode != 0:
    raise ToolError(f"{binary} failed to list benchmarks")
  return frozenset(
    line.strip() for line in result.stdout.splitlines() if line.strip()
  )


def comparable_sentinels(
  config: Config,
  base_names: frozenset[str],
  head_names: frozenset[str],
) -> tuple[dict[str, Sentinel], dict[str, str]]:
  """Split sentinels into comparable and skipped-with-reason.

  A sentinel renamed or removed on one side cannot be compared; it is
  reported rather than silently dropped. The caller decides what an
  empty comparable set means.
  """
  comparable = {}
  skipped = {}
  for name, sentinel in config.sentinels.items():
    if name not in base_names:
      skipped[name] = "not registered in the base binary"
    elif name not in head_names:
      skipped[name] = "not registered in the head binary"
    else:
      comparable[name] = sentinel
  return comparable, skipped


def binary_scope(
  sentinels: Mapping[str, Sentinel], binary: str
) -> tuple[dict[str, Sentinel], list[str]]:
  """Split the default set into members of `binary` and the rest.

  A sentinel declared for other binaries only is not expected in this
  one; a declared member that is missing stays a skipped, inconclusive
  comparison.
  """
  members = {
    name: sentinel
    for name, sentinel in sentinels.items()
    if not sentinel.binaries or binary in sentinel.binaries
  }
  if not members:
    raise ToolError(f"no sentinel declares membership in {binary}")
  return members, sorted(set(sentinels) - set(members))


def round_sides(round_index: int) -> tuple[str, str]:
  """Alternate which side runs first to cancel machine drift."""
  if round_index % 2 == 0:
    return ("base", "head")
  return ("head", "base")


def run_binary(
  binary: Path,
  filter_re: str,
  metrics: Mapping[str, str],
) -> dict[str, float]:
  """Run one benchmark binary over the sentinel filter."""
  command = (
    str(binary),
    f"--benchmark_filter={filter_re}",
    "--benchmark_format=json",
  )
  try:
    result = subprocess.run(
      command, capture_output=True, text=True, timeout=1200
    )
  except (OSError, subprocess.TimeoutExpired) as error:
    raise ToolError(f"cannot run {binary}: {error}") from error
  if result.returncode != 0:
    raise ToolError(
      f"{binary} exited {result.returncode}: {result.stderr.strip()[:500]}"
    )
  return parse_results(result.stdout, metrics)


def collect(
  base_binary: Path,
  head_binary: Path,
  config: Config,
  runner=run_binary,
) -> dict[str, tuple[list[float], list[float]]]:
  """Collect interleaved samples for every sentinel from both sides."""
  metrics = {name: s.metric for name, s in config.sentinels.items()}
  filter_re = benchmark_filter(sorted(metrics))
  samples = {name: ([], []) for name in metrics}
  binaries = {"base": base_binary, "head": head_binary}
  for round_index in range(config.repetitions):
    for side in round_sides(round_index):
      values = runner(binaries[side], filter_re, metrics)
      for name, value in values.items():
        samples[name][0 if side == "base" else 1].append(value)
  return samples


def adjusted_confidence(confidence: float, comparisons: int) -> float:
  """Bonferroni-adjust a per-comparison confidence for a family size."""
  if comparisons <= 1:
    return confidence
  return 1.0 - (1.0 - confidence) / comparisons


def minimum_rounds(alpha: float) -> int:
  """The fewest independent rounds whose sample range covers the median.

  For n independent rounds from a continuous distribution, the interval
  between the smallest and largest round covers the population median
  with probability 1 - 2**(1 - n), so n >= 1 + log2(1/alpha) is needed
  for any distribution-free interval at two-sided level 1 - alpha. The
  percentile bootstrap reported here lies inside that range and is a
  heuristic estimate; the floor only rules out round counts at which no
  interval of the stated level exists.
  """
  if not (math.isfinite(alpha) and 0.0 < alpha < 1.0):
    raise ToolError(f"alpha must be strictly between 0 and 1, not {alpha!r}")
  rounds = 1
  # The tolerance keeps an exact power of two from costing a round to
  # floating-point round-off in the caller's alpha.
  while 2.0 ** (1 - rounds) > alpha * (1.0 + 1e-12):
    rounds += 1
  return rounds


def _paired_bootstrap_ci(
  ratios: Sequence[float],
  *,
  resamples: int,
  confidence: float,
  seed: int,
) -> tuple[float, float]:
  """Percentile bootstrap CI for the median per-round ratio minus one.

  Rounds are paired — base and head samples with the same index ran
  back to back under the same machine conditions — so the resampling
  unit is the per-round ratio, not the marginal samples.
  """
  rng = random.Random(seed)
  deltas = []
  for _ in range(resamples):
    sample = [rng.choice(ratios) for _ in ratios]
    deltas.append(statistics.median(sample) - 1.0)
  deltas.sort()
  tail = (1.0 - confidence) / 2.0
  # Conservative symmetric percentile indices: round the lower bound
  # down and mirror it, widening rather than narrowing the interval.
  low_index = int(tail * (len(deltas) - 1))
  high_index = len(deltas) - 1 - low_index
  return (deltas[low_index], deltas[high_index])


def evaluate_sentinel(
  name: str,
  base: Sequence[float],
  head: Sequence[float],
  *,
  effect_floor: float,
  materiality_ns: float,
  resamples: int,
  confidence: float,
  seed: int,
) -> SentinelResult:
  """Judge one sentinel's paired samples against both floors."""
  if len(base) != len(head):
    raise ToolError(f"{name}: unpaired sample counts {len(base)}/{len(head)}")
  for value in (*base, *head):
    if not (value > 0.0 and value == value and value != float("inf")):
      raise ToolError(f"{name}: non-finite or nonpositive sample {value!r}")
  ratios = [h / b for b, h in zip(base, head)]
  base_median = statistics.median(base)
  head_median = statistics.median(head)
  paired_delta = statistics.median(h - b for b, h in zip(base, head))
  delta_relative = statistics.median(ratios) - 1.0
  ci_low, ci_high = _paired_bootstrap_ci(
    ratios,
    resamples=resamples,
    confidence=confidence,
    seed=seed,
  )
  flagged = ci_low > effect_floor and paired_delta > materiality_ns
  return SentinelResult(
    name=name,
    base_median=base_median,
    head_median=head_median,
    delta_relative=delta_relative,
    ci_low=ci_low,
    ci_high=ci_high,
    flagged=flagged,
    base_samples=tuple(base),
    head_samples=tuple(head),
  )


def evaluate(
  samples: Mapping[str, tuple[list[float], list[float]]],
  config: Config,
  seed: int,
) -> list[SentinelResult]:
  """Judge every sentinel, with a per-sentinel derived seed."""
  results = []
  for index, name in enumerate(sorted(samples)):
    base, head = samples[name]
    results.append(
      evaluate_sentinel(
        name,
        base,
        head,
        effect_floor=config.effect_floor,
        materiality_ns=config.materiality_ns,
        resamples=config.resamples,
        confidence=config.confidence,
        seed=seed + index,
      )
    )
  return results


def sentinel_verdict(
  flagged: bool,
  confirmed: bool | None,
  *,
  immaterial: bool = False,
) -> str:
  """Combine the first pass and the confirmation pass into a verdict.

  A benchmark whose baseline runs below the scale where the effect
  floor can clear the materiality floor cannot flag by construction;
  reporting that as "pass" would present a refutation the statistics
  never performed, so it gets its own verdict instead.
  """
  if immaterial and not flagged:
    return "immaterial-scale"
  if not flagged:
    return "pass"
  return "regression" if confirmed else "advisory"


def run_verdict(verdicts: Sequence[str], *, incomplete: bool = False) -> str:
  """The run's verdict is its worst sentinel verdict.

  An incomplete comparison (a configured sentinel was never compared)
  cannot pass: only a confirmed regression among the compared sentinels
  outranks it.
  """
  if "regression" in verdicts:
    return "regression"
  if incomplete:
    return "inconclusive"
  if "advisory" in verdicts:
    return "advisory"
  return "pass"


def render_markdown(
  judged: Sequence[tuple[SentinelResult, str]],
  overall: str,
  *,
  mode: str,
  confidence: float = 0.95,
  skipped: Mapping[str, str] | None = None,
  binary: str = "tess_bench",
  not_in_binary: Sequence[str] = (),
  reason: str | None = None,
) -> str:
  """Render the step-summary table."""
  level = f"{confidence * 100.0:.4f}".rstrip("0").rstrip(".") + "%"
  lines = [
    f"### Paired sentinel run — **{overall}** ({mode} mode)",
    "",
    f"| Sentinel | Base median | Head median | Δ | {level} CI | Verdict |",
    "| --- | --- | --- | --- | --- | --- |",
  ]
  for result, verdict in judged:
    lines.append(
      f"| {result.name} "
      f"| {result.base_median:,.0f} ns "
      f"| {result.head_median:,.0f} ns "
      f"| {result.delta_relative:+.1%} "
      f"| [{result.ci_low:+.1%}, {result.ci_high:+.1%}] "
      f"| {verdict} |"
    )
  for name, why in sorted((skipped or {}).items()):
    lines.append(f"| {name} | — | — | — | — | skipped: {why} |")
  if not_in_binary:
    lines.append("")
    lines.append(
      f"Not built into `{binary}`, so not expected: "
      + ", ".join(f"`{name}`" for name in not_in_binary)
      + "."
    )
  if reason is not None:
    lines.append("")
    lines.append(f"Inconclusive: {reason}.")
  elif overall == "inconclusive":
    lines.append("")
    lines.append(
      "Inconclusive: configured sentinels were not compared, so the "
      "surviving comparisons cannot stand for the whole set. When the "
      "registration difference between the revisions is intentional, "
      "rerun with `--allow-unregistered`."
    )
  if mode == "shadow":
    lines.append("")
    lines.append(
      "Shadow mode: results are informational; the calibrated threshold "
      "gates remain authoritative (redesign section 4.3)."
    )
  lines.append("")
  lines.append(
    f"Investigating a verdict? Follow the [profiling protocol]"
    f"({PROTOCOL_URL}): counters first, reproduce paired locally, "
    "profile under `bench-profile`, record the outcome in the "
    "optimization log."
  )
  flagged = [
    result.name
    for result, verdict in judged
    if verdict in ("advisory", "regression")
  ]
  if flagged:
    lines.append("")
    lines.append("Local reproduction command (both revisions built per")
    lines.append(f"the protocol; this run compared `{binary}`):")
    lines.append("")
    lines.append("```sh")
    lines.append("python3 tools/paired_bench.py --mode confirm \\")
    lines.append(
      f"  --base-binary <base>/build/bench-only/bench/{binary} \\"
    )
    lines.append(f"  --head-binary build/bench-only/bench/{binary} \\")
    lines.append(
      "  --sentinels bench/sentinels.json --thresholds-dir bench/thresholds \\"
    )
    lines.append(f"  --suspects={','.join(flagged)}")
    lines.append("```")
  return "\n".join(lines) + "\n"


PROTOCOL_URL = "https://github.com/kindjie/tess/blob/main/CONTRIBUTING.md"

MAX_SUSPECTS = 64


def load_threshold_metrics(thresholds_dir: Path) -> dict[str, str]:
  """Map benchmark names to their gated metric from the manifests.

  Shared with the change-point detector and the trend renderer, so a
  confirmation measures the same metric the alert was raised on.
  """
  try:
    return _load_threshold_metrics(thresholds_dir)
  except _ThresholdsError as error:
    raise ToolError(str(error)) from error


def suspect_sentinels(
  names: Sequence[str],
  thresholds_dir: Path,
) -> dict[str, Sentinel]:
  """Build the confirmation set from predeclared suspect names.

  Formal confirmation is deliberately suspect-scoped: the Bonferroni
  family sizes to this list, and lists beyond MAX_SUSPECTS are refused
  because extreme-tail bootstrap intervals at broad scopes are not
  statistically valid at practical round counts.
  """
  cleaned = [name.strip() for name in names if name.strip()]
  if not cleaned:
    raise ToolError("no suspect benchmark names given")
  if len(cleaned) > MAX_SUSPECTS:
    raise ToolError(
      f"{len(cleaned)} suspects exceeds the {MAX_SUSPECTS} cap; formal "
      "confirmation is targeted — narrow the list to the change-point "
      "report's suspects"
    )
  metrics = load_threshold_metrics(thresholds_dir)
  return {
    name: Sentinel(metric=metrics.get(name, "cpu_time")) for name in cleaned
  }


def report_header(
  config: Config,
  verdict: str,
  *,
  args: argparse.Namespace,
  binary: str,
  skipped: Mapping[str, str],
  not_in_binary: Sequence[str],
  minimum_rounds: int,
) -> dict[str, Any]:
  """The fields every report carries, whatever its verdict."""
  return {
    "mode": args.mode,
    "verdict": verdict,
    "binary": binary,
    "repetitions": config.repetitions,
    "minimum_rounds": minimum_rounds,
    "confidence": config.confidence,
    "resamples": config.resamples,
    "skipped": dict(skipped),
    "not_in_binary": list(not_in_binary),
    "allow_unregistered": args.allow_unregistered,
  }


def write_inconclusive(
  config: Config, reason: str, level: float, **context: Any
) -> None:
  """Write an inconclusive report for a run that compared nothing."""
  args = context["args"]
  report = {
    **report_header(replace(config, confidence=level), "inconclusive",
                    **context),
    "reason": reason,
    "sentinels": {},
  }
  if args.json_out:
    args.json_out.write_text(
      json.dumps(report, indent=2) + "\n", encoding="utf-8"
    )
  summary = render_markdown(
    [],
    "inconclusive",
    mode=args.mode,
    confidence=level,
    skipped=context["skipped"],
    binary=context["binary"],
    not_in_binary=context["not_in_binary"],
    reason=reason,
  )
  if args.summary:
    args.summary.write_text(summary, encoding="utf-8")
  print(summary)


def parse_args(argv: Sequence[str]) -> argparse.Namespace:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("--base-binary", required=True, type=Path)
  parser.add_argument("--head-binary", required=True, type=Path)
  parser.add_argument("--sentinels", required=True, type=Path)
  parser.add_argument(
    "--suspects",
    help="comma/newline-separated benchmark names replacing the sentinel "
    "set for a targeted confirmation (statistics size to this list)",
  )
  parser.add_argument(
    "--thresholds-dir",
    type=Path,
    default=Path(__file__).resolve().parents[1] / "bench" / "thresholds",
    help=argparse.SUPPRESS,
  )
  parser.add_argument("--mode", choices=("shadow", "confirm"), required=True)
  parser.add_argument("--summary", type=Path)
  parser.add_argument("--json", dest="json_out", type=Path)
  parser.add_argument("--seed", type=int, default=20260729)
  parser.add_argument("--repetitions", type=int)
  parser.add_argument(
    "--binary",
    help="name of the benchmark target being compared, which selects "
    "the sentinels declaring membership in it (default: the head "
    "binary's file name)",
  )
  parser.add_argument(
    "--allow-unregistered",
    action="store_true",
    help="report sentinels missing from either binary as skipped without "
    "making the run inconclusive (for historical revisions whose "
    "registrations intentionally differ); requested suspects must "
    "still all be comparable",
  )
  return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
  args = parse_args(sys.argv[1:] if argv is None else argv)
  try:
    config = load_config(args.sentinels)
    if args.suspects:
      config = Config(
        sentinels=suspect_sentinels(
          args.suspects.replace(",", "\n").split("\n"),
          args.thresholds_dir,
        ),
        source_map={},
        repetitions=config.repetitions,
        effect_floor=config.effect_floor,
        materiality_ns=config.materiality_ns,
        resamples=config.resamples,
        confidence=config.confidence,
      )
    if args.repetitions is not None and args.repetitions < 1:
      raise ToolError("--repetitions must be at least 1")
    if args.repetitions:
      config = Config(
        sentinels=config.sentinels,
        source_map=config.source_map,
        repetitions=args.repetitions,
        effect_floor=config.effect_floor,
        materiality_ns=config.materiality_ns,
        resamples=config.resamples,
        confidence=config.confidence,
      )
    for binary in (args.base_binary, args.head_binary):
      if not Path(binary).is_file():
        raise ToolError(f"benchmark binary not found: {binary}")

    binary = args.binary or Path(args.head_binary).name
    not_in_binary: list[str] = []
    if not args.suspects:
      members, not_in_binary = binary_scope(config.sentinels, binary)
      config = replace(config, sentinels=members)

    base_names = list_benchmarks(args.base_binary)
    head_names = list_benchmarks(args.head_binary)
    comparable, skipped = comparable_sentinels(config, base_names, head_names)
    config = replace(config, sentinels=comparable)
    for name, reason in sorted(skipped.items()):
      print(f"skipping {name}: {reason}", flush=True)

    # Confirm mode fails on one confirmed regression, so it controls the
    # family-wise error across the compared set; shadow mode reports
    # each comparison at the configured level.
    comparisons = max(len(config.sentinels), 1)
    level = (
      adjusted_confidence(config.confidence, comparisons)
      if args.mode == "confirm"
      else config.confidence
    )
    floor = minimum_rounds(1.0 - level)
    context = {
      "args": args,
      "binary": binary,
      "skipped": skipped,
      "not_in_binary": not_in_binary,
      "minimum_rounds": floor,
    }
    reason = None
    if not config.sentinels:
      reason = "no expected sentinel is registered in both binaries"
    elif args.suspects and skipped:
      # A requested suspect that cannot be compared fails the
      # confirmation: the remaining suspects passing would otherwise
      # read as a refutation the run never performed.
      reason = "requested suspects unavailable for comparison: " + ", ".join(
        sorted(skipped)
      )
    if reason is not None:
      print(f"error: {reason}", file=sys.stderr)
      write_inconclusive(config, reason, level, **context)
      return 1
    if config.repetitions < floor:
      reason = (
        f"{config.repetitions} round(s) cannot support a {level:.6%} "
        f"interval over {len(config.sentinels)} comparison(s); a "
        f"distribution-free interval at that level needs at least {floor} "
        "rounds"
      )
      print(f"error: {reason}", file=sys.stderr)
      write_inconclusive(config, reason, level, **context)
      return 1 if args.mode == "confirm" else 0

    if args.mode == "confirm":
      # More resamples only steady the percentile estimate of the
      # narrower tails; the rounds are the evidence.
      tail = (1.0 - level) / 2.0
      config = replace(
        config,
        resamples=max(config.resamples, int(100.0 / max(tail, 1e-6))),
        confidence=level,
      )

    samples = collect(args.base_binary, args.head_binary, config)
    first_pass = evaluate(samples, config, seed=args.seed)
    flagged = [r for r in first_pass if r.flagged]
    confirmations: dict[str, bool] = {}
    rerun = {}
    if flagged:
      print(
        f"{len(flagged)} sentinel(s) flagged; re-running once to confirm",
        flush=True,
      )
      rerun_samples = collect(args.base_binary, args.head_binary, config)
      rerun = {
        r.name: r for r in evaluate(rerun_samples, config, seed=args.seed + 1)
      }
      confirmations = {r.name: rerun[r.name].flagged for r in flagged}

    judged = [
      (
        result,
        sentinel_verdict(
          result.flagged,
          confirmations.get(result.name),
          immaterial=(
            result.base_median * config.effect_floor <= config.materiality_ns
          ),
        ),
      )
      for result in first_pass
    ]
    overall = run_verdict(
      [verdict for _, verdict in judged],
      incomplete=bool(skipped) and not args.allow_unregistered,
    )

    report = {
      **report_header(config, overall, **context),
      "sentinels": {
        result.name: {
          "base_median_ns": result.base_median,
          "head_median_ns": result.head_median,
          "delta_relative": result.delta_relative,
          "ci_low": result.ci_low,
          "ci_high": result.ci_high,
          "verdict": verdict,
          "base_samples_ns": list(result.base_samples),
          "head_samples_ns": list(result.head_samples),
          **(
            {
              "confirmation": {
                "base_median_ns": rerun[result.name].base_median,
                "head_median_ns": rerun[result.name].head_median,
                "delta_relative": rerun[result.name].delta_relative,
                "ci_low": rerun[result.name].ci_low,
                "ci_high": rerun[result.name].ci_high,
                "flagged": rerun[result.name].flagged,
                "base_samples_ns": list(rerun[result.name].base_samples),
                "head_samples_ns": list(rerun[result.name].head_samples),
              }
            }
            if result.name in rerun
            else {}
          ),
        }
        for result, verdict in judged
      },
    }
    if args.json_out:
      args.json_out.write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8"
      )
    summary = render_markdown(
      judged,
      overall,
      mode=args.mode,
      confidence=config.confidence,
      skipped=skipped,
      binary=binary,
      not_in_binary=not_in_binary,
    )
    if args.summary:
      args.summary.write_text(summary, encoding="utf-8")
    print(summary)
  except ToolError as error:
    print(f"error: {error}", file=sys.stderr)
    return 1

  if args.mode == "confirm" and overall in ("regression", "inconclusive"):
    return 1
  return 0


if __name__ == "__main__":
  raise SystemExit(main())
