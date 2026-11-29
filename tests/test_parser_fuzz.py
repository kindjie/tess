"""Seeded fuzzing of the tooling parsers (redesign section 3.4).

Every parser here consumes data the repository does not hand-write:
Google Benchmark JSON emitted by a run that may have been killed
mid-write, a sentinel file edited by hand, benchmark listings from a
binary built at some other commit, git push ranges. Malformed input is
therefore a normal operating condition, not an abuse case.

The property is not "never fails" -- refusing bad input is the job.
It is that a parser fails *diagnosably*: an explicit tool error naming
the file and the problem, rather than a KeyError or an IndexError from
somewhere in the middle, which tells an operator nothing about which
file to look at.

Seeded and deterministic, like the C++ property harness: a failure
prints the seed and the exact input that produced it.
"""

from __future__ import annotations

import json
import random
import sys
from pathlib import Path
from typing import Any, Callable

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import benchmark_thresholds  # noqa: E402
import paired_bench  # noqa: E402

# The one refusal each parser's command line reports cleanly: each
# tool's `main` catches only its own ToolError, so anything else --
# including a raw KeyError, TypeError or ValueError from the standard
# library -- reaches the operator as a traceback naming no file.
THRESHOLDS_REFUSAL = benchmark_thresholds.ToolError
PAIRED_REFUSAL = paired_bench.ToolError

SEEDS = 200


def random_json_text(rng: random.Random) -> str:
  """A payload that is plausible JSON, valid or not."""
  shape = rng.randrange(9)
  if shape == 0:
    return ""
  if shape == 1:
    return rng.choice(["null", "[]", "{}", "0", '"x"', "true"])
  if shape == 2:
    # Truncated: exactly what a killed benchmark run leaves behind.
    full = json.dumps({"benchmarks": [{"name": "a", "real_time": 1.0}]})
    return full[: rng.randrange(len(full))]
  if shape == 3:
    return json.dumps({"benchmarks": random_benchmarks(rng)})
  if shape == 4:
    return json.dumps(random_value(rng, depth=0))
  if shape == 5:
    return json.dumps({"sentinels": random_value(rng, depth=0)})
  if shape == 6:
    return json.dumps({
      "sentinels": {"a": {"metric": "real_time"}},
      "parameters": random_value(rng, depth=0),
    })
  if shape == 7:
    # Fully valid for BOTH paired parsers. Without a shape every target
    # accepts, all 200 seeds are rejected and the property holds without
    # a success path ever running -- which a json.loads check cannot
    # detect, because parsable is not the same as acceptable.
    return json.dumps(valid_payload(rng))
  return "".join(rng.choice('{}[]",:0123456789ntrue lfas') for _ in range(30))


def valid_payload(rng: random.Random) -> dict[str, Any]:
  """A payload both paired parsers accept, with varying numbers."""
  return {
    "benchmarks": [
      {
        "name": name,
        "real_time": rng.uniform(1.0, 1000.0),
        "cpu_time": rng.uniform(1.0, 1000.0),
        "time_unit": rng.choice(["ns", "us", "ms"]),
      }
      for name in ("a", "b")
    ],
    "sentinels": {
      "a": {"metric": "real_time"},
      "b": {"metric": "cpu_time"},
    },
    "parameters": {
      "repetitions": rng.randrange(1, 9),
      "effect_floor_relative": rng.uniform(0.01, 0.5),
      "materiality_floor_ns": rng.uniform(1.0, 1000.0),
      "bootstrap_resamples": rng.randrange(10, 100),
      "confidence": rng.uniform(0.5, 0.99),
    },
  }


def random_benchmarks(rng: random.Random) -> Any:
  """A benchmarks array with fields randomly missing or mistyped."""
  entries = []
  for _ in range(rng.randrange(4)):
    entry: dict[str, Any] = {}
    if rng.random() < 0.8:
      entry["name"] = rng.choice(["a", "", "a/b:1", 5, None])
    if rng.random() < 0.8:
      entry["real_time"] = rng.choice([1.0, "slow", None, -1, 1e308])
    if rng.random() < 0.5:
      entry["time_unit"] = rng.choice(["ns", "us", "fortnight", "", None])
    if rng.random() < 0.3:
      entry["aggregate_name"] = rng.choice(["mean", "median", 7])
    entries.append(entry)
  if rng.random() < 0.2:
    return rng.choice([{}, "benchmarks", 0, None])
  return entries


def random_value(rng: random.Random, depth: int) -> Any:
  """An arbitrary small JSON value."""
  if depth > 2:
    return rng.choice([0, "", None, True])
  kind = rng.randrange(7)
  if kind == 0:
    return None
  if kind == 1:
    return rng.choice([0, -1, 10**18, 0.5, float("1e308")])
  if kind == 2:
    return rng.choice(["", "x", "real_time", "\x00", "\N{SNOWMAN}"])
  if kind == 3:
    return [random_value(rng, depth + 1) for _ in range(rng.randrange(3))]
  if kind == 4:
    return {
      rng.choice(["a", "metric", "repetitions", ""]): random_value(
        rng, depth + 1
      )
      for _ in range(rng.randrange(3))
    }
  if kind == 5:
    return True
  return {}


def assert_diagnosable(
  call: Callable[[], Any],
  seed: int,
  payload: str,
  what: str,
  refusal: type[Exception],
  names: str,
) -> bool:
  """A parser must succeed or refuse in a way that names the problem.

  `refusal` is the parser's documented refusal type and `names` the
  text its diagnostic must contain (the file, or the input it parses).
  Returns whether the input was accepted.
  """
  try:
    call()
  except refusal as error:
    message = str(error)
    if names not in message or len(message) <= len(names):
      pytest.fail(
        f"{what} refused seed {seed} without naming {names!r} and the "
        f"problem.\nReproduce with input: {payload!r}\nError: {message!r}"
      )
    return False
  except Exception as error:  # noqa: BLE001 - any other type is the bug
    pytest.fail(
      f"{what} raised {type(error).__name__} on seed {seed}, which tells "
      f"an operator nothing about what to fix.\n"
      f"Reproduce with input: {payload!r}\nError: {error}"
    )
  return True


def threshold_load(path: Path) -> Callable[[], Any]:
  return lambda: benchmark_thresholds.load_json(path)


def paired_parse(payload: str) -> Callable[[], Any]:
  metrics = {"a": "real_time", "b": "cpu_time"}
  return lambda: paired_bench.parse_results(payload, metrics)


def paired_config(path: Path) -> Callable[[], Any]:
  return lambda: paired_bench.load_config(path)


@pytest.mark.parametrize("seed", range(1, SEEDS + 1))
def test_threshold_json_loading_is_diagnosable(
  seed: int, tmp_path: Path
) -> None:
  """Threshold JSON loading names the file it could not read."""
  rng = random.Random(seed)
  payload = random_json_text(rng)
  path = tmp_path / "bench.json"
  path.write_text(payload, encoding="utf-8")
  assert_diagnosable(
    threshold_load(path),
    seed,
    payload,
    "benchmark_thresholds.load_json",
    THRESHOLDS_REFUSAL,
    str(path),
  )


@pytest.mark.parametrize("seed", range(1, SEEDS + 1))
def test_paired_bench_result_parsing_is_diagnosable(seed: int) -> None:
  """Benchmark output parsing reports unparseable payloads as such."""
  rng = random.Random(seed)
  payload = random_json_text(rng)
  assert_diagnosable(
    paired_parse(payload),
    seed,
    payload,
    "paired_bench.parse_results",
    PAIRED_REFUSAL,
    "benchmark output",
  )


# Hand-written payloads the random generator does not reach: a timing
# too large for a float, and rows a reporter marks as non-measurements.
PAIRED_EDGE_PAYLOADS = (
  '{"benchmarks": [{"name": "a", "real_time": 1' + "0" * 350 + '}]}',
  '{"benchmarks": [{"name": "a", "real_time": 1.0},'
  ' {"name": "a", "real_time": 2.0}]}',
  '{"benchmarks": [{"name": "a", "real_time": 1.0,'
  ' "error_occurred": true, "error_message": "x"}]}',
  '{"benchmarks": [{"name": "a", "real_time": 1.0,'
  ' "skipped": true, "skip_message": "x"}]}',
  '{"benchmarks": [{"name": "a", "real_time": true}]}',
)


@pytest.mark.parametrize("payload", PAIRED_EDGE_PAYLOADS)
def test_paired_bench_refuses_edge_payloads_by_name(payload: str) -> None:
  call = lambda: paired_bench.parse_results(payload, {"a": "real_time"})
  assert not assert_diagnosable(
    call, 0, payload, "paired_bench.parse_results", PAIRED_REFUSAL,
    "benchmark output",
  )


@pytest.mark.parametrize("seed", range(1, SEEDS + 1))
def test_paired_bench_config_loading_is_diagnosable(
  seed: int, tmp_path: Path
) -> None:
  """Sentinel loading names the field a hand edit got wrong."""
  rng = random.Random(seed)
  payload = random_json_text(rng)
  path = tmp_path / "sentinels.json"
  path.write_text(payload, encoding="utf-8")
  assert_diagnosable(
    paired_config(path),
    seed,
    payload,
    "paired_bench.load_config",
    PAIRED_REFUSAL,
    str(path),
  )


def test_the_fuzzer_can_actually_fail() -> None:
  """A fuzz harness that has never failed cannot be trusted to.

  Without this, a bug in `assert_diagnosable` -- catching too much,
  or calling nothing at all -- would leave every seed passing while
  proving nothing, which is the failure mode this whole phase exists
  to eliminate.
  """

  def raising(error: BaseException) -> Callable[[], None]:
    def call() -> None:
      raise error

    return call

  # Raw standard-library errors are exactly what the CLIs would print
  # as tracebacks, so each must fail the harness, as must the other
  # parser's refusal type. pytest.fail raises Failed, which derives
  # from BaseException, not Exception -- catching Exception here would
  # silently miss it.
  for error in (
    IndexError("list index out of range"),
    KeyError("repetitions"),
    TypeError("'NoneType' object is not subscriptable"),
    ValueError("could not convert string to float: 'slow'"),
    benchmark_thresholds.ToolError("sentinels.json: wrong tool"),
  ):
    with pytest.raises(BaseException) as excinfo:
      assert_diagnosable(
        raising(error), 1, "payload", "probe", PAIRED_REFUSAL,
        "sentinels.json",
      )
    assert "tells an operator nothing" in str(excinfo.value), error

  # A refusal of the right type must still name its input and problem.
  for message in ("defines no sentinels", "sentinels.json"):
    with pytest.raises(BaseException) as excinfo:
      assert_diagnosable(
        raising(paired_bench.ToolError(message)), 1, "payload", "probe",
        PAIRED_REFUSAL, "sentinels.json",
      )
    assert "without naming" in str(excinfo.value), message

  # And a documented refusal must pass, or every parser would look
  # broken.
  assert not assert_diagnosable(
    raising(paired_bench.ToolError("sentinels.json defines no sentinels")),
    1, "payload", "probe", PAIRED_REFUSAL, "sentinels.json",
  )


def test_every_parser_reaches_a_success_path(tmp_path: Path) -> None:
  """Each target must accept at least one seed, not merely parse one.

  The first version of this checked only that `json.loads` succeeded on
  some payload. Syntactically valid JSON is not valid INPUT: the paired
  parsers require specific benchmark names and parameter keys, so every
  one of the 200 seeds was rejected while this assertion passed. A
  parser that rejected literally everything would have satisfied it.
  """
  accepted = {"load_json": 0, "parse_results": 0, "load_config": 0}
  refused = dict.fromkeys(accepted, 0)

  for seed in range(1, SEEDS + 1):
    payload = random_json_text(random.Random(seed))
    path = tmp_path / f"payload-{seed}.json"
    path.write_text(payload, encoding="utf-8")
    for name, call, refusal, names in (
      ("load_json", threshold_load(path), THRESHOLDS_REFUSAL, str(path)),
      ("parse_results", paired_parse(payload), PAIRED_REFUSAL,
       "benchmark output"),
      ("load_config", paired_config(path), PAIRED_REFUSAL, str(path)),
    ):
      if assert_diagnosable(call, seed, payload, name, refusal, names):
        accepted[name] += 1
      else:
        refused[name] += 1

  # Both paths, per parser: one that accepts everything satisfies the
  # diagnosability property as vacuously as one that refuses everything.
  for name in accepted:
    assert accepted[name] > 0, f"{name} accepted no seed"
    assert refused[name] > 0, f"{name} refused no seed"
