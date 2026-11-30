"""Tests for the paired base-vs-head sentinel benchmark runner."""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import paired_bench  # noqa: E402


REPO = Path(__file__).resolve().parents[1]
ROOT = REPO
SENTINELS = REPO / "bench" / "sentinels.json"


def _config():
  return paired_bench.load_config(REPO / "bench" / "sentinels.json")


# --- Sentinel definitions and the section 4.5 completeness contract ---


def test_sentinel_names_exist_in_threshold_files():
  gated = {}
  for path in (REPO / "bench" / "thresholds").glob("*.json"):
    gated.update(json.loads(path.read_text())["benchmarks"])

  missing = [s for s in _config().sentinels if s not in gated]

  assert missing == []


def test_confirmed_catch_sentinels_are_present():
  config = _config()
  required = (
    "path/cached_astar_batch_100_mixed_repeated_room_portals_512x512",
    "path/field_product_cache_hit_replay_room_portals_512x512",
    "path/nearest_target_product_100_starts_room_portals_512x512",
    "path/weighted_batch_planner_100_neargoal_open_512x512",
  )

  for name in required:
    assert name in config.sentinels


def test_every_public_source_directory_is_mapped_or_explained():
  config = _config()
  directories = sorted(
    f"include/tess/{entry.name}/"
    for entry in (REPO / "include" / "tess").iterdir()
    if entry.is_dir()
  )

  unmapped = [d for d in directories if d not in config.source_map]

  assert unmapped == []


def test_root_umbrella_headers_are_mapped():
  config = _config()
  root_headers = [
    entry
    for entry in (REPO / "include" / "tess").iterdir()
    if entry.suffix == ".h"
  ]

  assert root_headers  # tess.h and friends exist
  entry = config.source_map["include/tess/"]
  assert isinstance(entry, list) and entry


def test_source_map_and_perf_classifier_agree():
  """Sentinel-mapped areas are exactly the perf-sensitive ones.

  Section 4.5: a perf-sensitive source area with no sentinel
  representative must fail. The inverse also holds — an area declared
  unrepresented must not trigger the paired run it cannot inform.
  """
  import ci_changes

  config = _config()

  for directory, entry in config.source_map.items():
    probe = directory + "some_header.h"
    if isinstance(entry, dict):
      assert not ci_changes.is_perf_sensitive_path(probe), directory
    else:
      assert ci_changes.is_perf_sensitive_path(probe), directory


def test_mapped_sentinels_are_defined_and_reasons_are_nonempty():
  config = _config()

  for directory, entry in config.source_map.items():
    if isinstance(entry, dict):
      assert entry["unrepresented"].strip(), directory
    else:
      for sentinel in entry:
        assert sentinel in config.sentinels, (directory, sentinel)


def test_sentinel_metrics_are_known_kinds():
  for name, sentinel in _config().sentinels.items():
    assert sentinel.metric in ("cpu_time", "real_time"), name


# --- Benchmark output parsing and the run plan ---


def test_benchmark_filter_anchors_every_name():
  filter_re = paired_bench.benchmark_filter(("a/b", "c/d_10k"))

  assert filter_re == "^(a/b|c/d_10k)$"


def test_parse_results_extracts_the_configured_metric():
  payload = {
    "benchmarks": [
      {"name": "a/b", "cpu_time": 100.0, "real_time": 200.0},
      {"name": "c/d", "cpu_time": 300.0, "real_time": 400.0},
    ]
  }
  metrics = {"a/b": "cpu_time", "c/d": "real_time"}

  values = paired_bench.parse_results(json.dumps(payload), metrics)

  assert values == {"a/b": 100.0, "c/d": 400.0}


def test_parse_results_fails_closed_on_missing_sentinel():
  payload = {"benchmarks": [{"name": "a/b", "cpu_time": 1.0}]}

  with pytest.raises(paired_bench.ToolError):
    paired_bench.parse_results(
      json.dumps(payload), {"a/b": "cpu_time", "missing/one": "cpu_time"}
    )


def test_round_sides_alternate_to_cancel_drift():
  order = [paired_bench.round_sides(i) for i in range(4)]

  assert order == [
    ("base", "head"),
    ("head", "base"),
    ("base", "head"),
    ("head", "base"),
  ]


# --- Statistics ---


def test_bootstrap_flags_a_large_consistent_regression():
  base = [100.0] * 10
  head = [130.0] * 10

  result = paired_bench.evaluate_sentinel(
    "s",
    base,
    head,
    effect_floor=0.08,
    materiality_ns=2.0,
    resamples=500,
    confidence=0.95,
    seed=7,
  )

  assert result.flagged
  assert result.delta_relative == pytest.approx(0.30, abs=0.01)


def test_bootstrap_does_not_flag_noise_straddling_zero():
  base = [100.0, 130.0, 90.0, 120.0, 110.0, 95.0, 125.0, 105.0]
  head = [102.0, 128.0, 92.0, 118.0, 112.0, 93.0, 127.0, 103.0]

  result = paired_bench.evaluate_sentinel(
    "s",
    base,
    head,
    effect_floor=0.08,
    materiality_ns=2.0,
    resamples=500,
    confidence=0.95,
    seed=7,
  )

  assert not result.flagged


def test_materiality_floor_suppresses_tiny_absolute_shifts():
  base = [10.0] * 10
  head = [13.0] * 10  # +30% but only 3 ns absolute

  result = paired_bench.evaluate_sentinel(
    "s",
    base,
    head,
    effect_floor=0.08,
    materiality_ns=2000.0,
    resamples=500,
    confidence=0.95,
    seed=7,
  )

  assert not result.flagged


def test_bootstrap_is_deterministic_for_a_seed():
  base = [100.0, 105.0, 98.0, 110.0, 102.0]
  head = [115.0, 118.0, 112.0, 121.0, 116.0]

  first = paired_bench.evaluate_sentinel(
    "s", base, head,
    effect_floor=0.08, materiality_ns=2.0,
    resamples=500, confidence=0.95, seed=42,
  )
  second = paired_bench.evaluate_sentinel(
    "s", base, head,
    effect_floor=0.08, materiality_ns=2.0,
    resamples=500, confidence=0.95, seed=42,
  )

  assert first == second


# --- Verdicts and rendering ---


def test_verdicts_combine_first_and_confirmation_passes():
  assert paired_bench.sentinel_verdict(False, None) == "pass"
  assert paired_bench.sentinel_verdict(True, False) == "advisory"
  assert paired_bench.sentinel_verdict(True, True) == "regression"


def test_run_verdict_is_the_worst_sentinel_verdict():
  assert paired_bench.run_verdict(["pass", "pass"]) == "pass"
  assert paired_bench.run_verdict(["pass", "advisory"]) == "advisory"
  assert (
    paired_bench.run_verdict(["advisory", "regression"]) == "regression"
  )
  assert paired_bench.run_verdict([]) == "pass"


def test_markdown_summary_names_every_sentinel_and_verdict():
  result = paired_bench.SentinelResult(
    name="path/x",
    base_median=100.0,
    head_median=130.0,
    delta_relative=0.3,
    ci_low=0.25,
    ci_high=0.35,
    flagged=True,
  )

  summary = paired_bench.render_markdown(
    [(result, "advisory")], "advisory", mode="shadow"
  )

  assert "path/x" in summary
  assert "advisory" in summary
  assert "+30.0%" in summary


# --- Orchestration against a fake benchmark binary ---


def _fake_binary(path, values):
  payload = {
    "benchmarks": [
      {"name": name, "cpu_time": value, "real_time": value}
      for name, value in values.items()
    ]
  }
  names = "\n".join(values)
  path.write_text(
    "#!/bin/sh\n"
    'case "$1" in\n'
    "  --benchmark_list_tests=*)\n"
    f"    cat <<'NAMES'\n{names}\nNAMES\n"
    "    exit 0;;\n"
    "esac\n"
    "cat <<'JSON'\n" + json.dumps(payload) + "\nJSON\n",
    encoding="utf-8",
  )
  path.chmod(0o755)


def _sentinel_file(path, names, *, repetitions=6, binaries=None):
  sentinels = {}
  for name in names:
    sentinels[name] = {"metric": "cpu_time"}
    if binaries is not None and name in binaries:
      sentinels[name]["binaries"] = binaries[name]
  config = {
    "version": 1,
    "sentinels": sentinels,
    "source_map": {},
    "parameters": {
      # Six rounds: the fewest whose sample range covers the median at
      # 95% (1 - 2**-5 >= 0.95), the floor for a single comparison.
      "repetitions": repetitions,
      "effect_floor_relative": 0.08,
      "materiality_floor_ns": 2.0,
      "bootstrap_resamples": 200,
      "confidence": 0.95,
    },
  }
  path.write_text(json.dumps(config), encoding="utf-8")


def test_main_reports_pass_for_identical_binaries(tmp_path, capsys):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 101.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  summary = tmp_path / "summary.md"
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--summary", str(summary),
      "--json", str(out),
      "--mode", "shadow",
      "--seed", "7",
    )
  )

  assert code == 0
  report = json.loads(out.read_text())
  assert report["verdict"] == "pass"
  assert summary.read_text().count("a/b") == 1


def test_main_confirms_regressions_and_gates_in_confirm_mode(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 150.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "confirm",
      "--seed", "7",
    )
  )

  assert code == 1
  report = json.loads(out.read_text())
  assert report["verdict"] == "regression"
  assert report["sentinels"]["a/b"]["verdict"] == "regression"


def test_main_shadow_mode_never_fails_on_regressions(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 150.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "shadow",
      "--seed", "7",
    )
  )

  assert code == 0
  assert json.loads(out.read_text())["verdict"] == "regression"


def test_main_fails_closed_when_a_binary_is_missing(tmp_path):
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])

  code = paired_bench.main(
    (
      "--base-binary", str(tmp_path / "absent"),
      "--head-binary", str(tmp_path / "absent2"),
      "--sentinels", str(sentinels),
      "--mode", "shadow",
    )
  )

  assert code == 1


def test_pairing_detects_a_shift_marginal_stats_would_miss():
  # Huge round-to-round variance, but head is +15% of base every round:
  # the paired ratios are exact while marginal medians are noise.
  base = [100.0, 900.0, 300.0, 700.0, 500.0, 200.0, 800.0, 400.0]
  head = [round(value * 1.15, 6) for value in base]

  result = paired_bench.evaluate_sentinel(
    "s",
    base,
    head,
    effect_floor=0.08,
    materiality_ns=2.0,
    resamples=500,
    confidence=0.95,
    seed=7,
  )

  assert result.flagged
  assert result.delta_relative == pytest.approx(0.15, abs=0.001)


def test_unpaired_sample_counts_fail_closed():
  with pytest.raises(paired_bench.ToolError):
    paired_bench.evaluate_sentinel(
      "s",
      [1.0, 2.0],
      [1.0],
      effect_floor=0.08,
      materiality_ns=2.0,
      resamples=100,
      confidence=0.95,
      seed=7,
    )


def test_confirm_mode_confidence_is_bonferroni_adjusted():
  assert paired_bench.adjusted_confidence(0.95, 1) == 0.95
  assert paired_bench.adjusted_confidence(0.95, 12) == pytest.approx(
    1.0 - 0.05 / 12
  )


def test_main_skips_sentinels_missing_from_one_side(tmp_path, capsys):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  # The head renamed b/old to b/new: neither name is comparable, and the
  # run reports the skip instead of aborting.
  _fake_binary(base, {"a/b": 100.0, "b/old": 50.0})
  _fake_binary(head, {"a/b": 101.0, "b/new": 50.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b", "b/old", "b/new"])
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "shadow",
      "--seed", "7",
    )
  )

  assert code == 0  # shadow mode reports; it never gates
  report = json.loads(out.read_text())
  # The surviving comparison passed, but two configured sentinels were
  # never compared, so the run cannot claim a pass.
  assert report["verdict"] == "inconclusive"
  assert report["skipped"] == {
    "b/new": "not registered in the base binary",
    "b/old": "not registered in the head binary",
  }
  assert set(report["sentinels"]) == {"a/b"}


def _dropped_sentinel_run(tmp_path, *extra):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  # The head drops c/d; a/b is unchanged and passes on its own.
  _fake_binary(base, {"a/b": 100.0, "c/d": 100.0})
  _fake_binary(head, {"a/b": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b", "c/d"])
  out = tmp_path / "out.json"
  summary = tmp_path / "summary.md"
  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--summary", str(summary),
      "--mode", "confirm",
      "--seed", "7",
      *extra,
    )
  )
  return code, json.loads(out.read_text()), summary.read_text()


def test_confirmation_with_a_dropped_sentinel_is_inconclusive(tmp_path):
  code, report, summary = _dropped_sentinel_run(tmp_path)

  assert code == 1
  assert report["verdict"] == "inconclusive"
  assert report["allow_unregistered"] is False
  assert report["sentinels"]["a/b"]["verdict"] == "pass"
  assert "**inconclusive**" in summary
  assert "--allow-unregistered" in summary


def test_allow_unregistered_accepts_intentional_registration_drift(
  tmp_path,
):
  code, report, summary = _dropped_sentinel_run(
    tmp_path, "--allow-unregistered"
  )

  assert code == 0
  assert report["verdict"] == "pass"
  assert report["allow_unregistered"] is True
  assert report["skipped"] == {"c/d": "not registered in the head binary"}
  assert "skipped: not registered in the head binary" in summary


def _thresholds_dir(tmp_path, names):
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()
  (thresholds / "suite.json").write_text(
    json.dumps(
      {"benchmarks": {name: {"max_cpu_time_ns": 1e9} for name in names}}
    ),
    encoding="utf-8",
  )
  return thresholds


def test_allow_unregistered_does_not_excuse_requested_suspects(
  tmp_path, capsys
):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"fields/x": 100.0})
  _fake_binary(head, {"fields/x": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["ignored/sentinel"])
  thresholds = _thresholds_dir(tmp_path, ["fields/x", "fields/renamed"])
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--suspects", "fields/x,fields/renamed",
      "--thresholds-dir", str(thresholds),
      "--allow-unregistered",
      "--json", str(out),
      "--mode", "confirm",
    )
  )

  assert code == 1
  assert "requested suspects unavailable for comparison: fields/renamed" in (
    capsys.readouterr().err
  )
  report = json.loads(out.read_text())
  assert report["verdict"] == "inconclusive"
  assert report["skipped"] == {
    "fields/renamed": "not registered in the base binary"
  }


def test_default_scope_follows_declared_binary_membership(tmp_path):
  # The topology sentinel is built only into tess_bench, so a run over
  # the diagnostics binary does not expect it and can pass.
  base = tmp_path / "base" / "tess_bench_diagnostics"
  head = tmp_path / "head" / "tess_bench_diagnostics"
  base.parent.mkdir()
  head.parent.mkdir()
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(
    sentinels,
    ["a/b", "topology/t"],
    binaries={
      "a/b": ["tess_bench", "tess_bench_diagnostics"],
      "topology/t": ["tess_bench"],
    },
  )
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "confirm",
    )
  )

  assert code == 0
  report = json.loads(out.read_text())
  assert report["verdict"] == "pass"
  assert report["binary"] == "tess_bench_diagnostics"
  assert report["skipped"] == {}
  assert report["not_in_binary"] == ["topology/t"]


def test_an_expected_member_missing_from_its_binary_stays_inconclusive(
  tmp_path,
):
  base = tmp_path / "base" / "tess_bench"
  head = tmp_path / "head" / "tess_bench"
  base.parent.mkdir()
  head.parent.mkdir()
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(
    sentinels,
    ["a/b", "topology/t"],
    binaries={"a/b": ["tess_bench"], "topology/t": ["tess_bench"]},
  )
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "confirm",
    )
  )

  assert code == 1
  report = json.loads(out.read_text())
  assert report["verdict"] == "inconclusive"
  assert report["skipped"] == {
    "topology/t": "not registered in the base binary"
  }


def test_a_binary_no_sentinel_declares_is_refused(tmp_path, capsys):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"], binaries={"a/b": ["tess_bench"]})

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--mode", "confirm",
    )
  )

  assert code == 1
  assert "no sentinel declares membership in head_bench" in (
    capsys.readouterr().err
  )


def test_membership_must_be_a_list_of_names(tmp_path):
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"], binaries={"a/b": "tess_bench"})

  with pytest.raises(paired_bench.ToolError, match="'binaries'"):
    paired_bench.load_config(sentinels)


def test_repo_sentinel_membership_matches_the_build():
  """Each sentinel's declared binaries are exactly those compiling it.

  Membership is derived here from bench/CMakeLists.txt: a sentinel
  belongs to every paired binary whose source list contains the file
  that registers its name.
  """
  config = json.loads(SENTINELS.read_text(encoding="utf-8"))
  cmake = (ROOT / "bench" / "CMakeLists.txt").read_text(encoding="utf-8")
  sources = {}
  for binary in ("tess_bench", "tess_bench_diagnostics"):
    match = re.search(
      rf"add_executable\(\s*{binary}\s+([^)]*)\)", cmake
    )
    assert match, binary
    sources[binary] = set(match.group(1).split())
    # Optional providers add their sources later.
    for extra in re.findall(
      rf"target_sources\(\s*{binary}\s+PRIVATE\s+([^)]*)\)", cmake
    ):
      sources[binary].update(extra.split())
  sources_by_file = {
    path.name: path.read_text(encoding="utf-8")
    for path in (ROOT / "bench").glob("*.cc")
  }
  for name, entry in config["sentinels"].items():
    files = {
      file
      for file, text in sources_by_file.items()
      if f'"{name}"' in text
    }
    assert len(files) == 1, (name, files)
    expected = sorted(
      binary for binary, listed in sources.items() if files & listed
    )
    assert entry.get("binaries") == expected, name


# --- Minimum evidence for formal confirmation ---


def test_minimum_rounds_is_the_range_coverage_floor():
  # Coverage of the median by the sample range is 1 - 2**(1 - n).
  assert paired_bench.minimum_rounds(0.05) == 6
  assert paired_bench.minimum_rounds(0.05 / 14) == 10
  assert paired_bench.minimum_rounds(0.05 / 64) == 12
  # An exact power of two needs no extra round from float round-off.
  assert paired_bench.minimum_rounds(2.0**-9) == 10
  for alpha in (0.05, 0.01, 0.001, 0.05 / 14, 0.05 / 64):
    rounds = paired_bench.minimum_rounds(alpha)
    assert 2.0 ** (1 - rounds) <= alpha < 2.0 ** (2 - rounds)


def test_shipped_defaults_against_the_round_floor():
  """Records which shipped scopes the shipped rounds can resolve."""
  config = paired_bench.load_config(SENTINELS)

  def floor(comparisons):
    confidence = paired_bench.adjusted_confidence(
      config.confidence, comparisons
    )
    return paired_bench.minimum_rounds(1.0 - confidence)

  assert config.repetitions == 10
  assert floor(len(config.sentinels)) == 10
  # The largest suspect list ten rounds can confirm; the 64 cap needs 12.
  assert floor(25) == 10 and floor(26) == 11
  assert floor(paired_bench.MAX_SUSPECTS) == 12


def test_run_verdict_ranks_inconclusive_below_regression_only():
  assert paired_bench.run_verdict(["pass"], incomplete=True) == (
    "inconclusive"
  )
  assert paired_bench.run_verdict(["advisory"], incomplete=True) == (
    "inconclusive"
  )
  assert paired_bench.run_verdict(["regression"], incomplete=True) == (
    "regression"
  )


def test_confirm_mode_refuses_one_round(tmp_path, capsys):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 150.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "confirm",
      "--repetitions", "1",
    )
  )

  assert code == 1
  # Too few rounds is recorded as an inconclusive artifact, not a pass,
  # a regression, or a missing report.
  report = json.loads(out.read_text())
  assert report["verdict"] == "inconclusive"
  assert report["sentinels"] == {}
  assert report["minimum_rounds"] == 6
  assert "at least 6 rounds" in capsys.readouterr().out


def test_shadow_mode_records_too_few_rounds_without_failing(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"], repetitions=5)
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "shadow",
    )
  )

  assert code == 0
  assert json.loads(out.read_text())["verdict"] == "inconclusive"


@pytest.mark.parametrize("confidence", [0.0, 1.0, -0.5, 1.5, "NaN", 1e400])
def test_confidence_must_lie_strictly_between_zero_and_one(
  tmp_path, confidence
):
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  data = json.loads(sentinels.read_text())
  data["parameters"]["confidence"] = (
    float(confidence) if isinstance(confidence, str) else confidence
  )
  sentinels.write_text(json.dumps(data))

  with pytest.raises(paired_bench.ToolError, match="confidence"):
    paired_bench.load_config(sentinels)


def test_confirm_mode_round_floor_grows_with_the_family(tmp_path, capsys):
  names = [f"s/{index}" for index in range(14)]
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {name: 100.0 for name in names})
  _fake_binary(head, {name: 100.0 for name in names})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, names)

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--mode", "confirm",
      "--repetitions", "9",  # enough for twelve comparisons, not 14
    )
  )

  assert code == 1
  assert "at least 10 rounds" in capsys.readouterr().out


def test_report_preserves_per_round_samples(tmp_path):
  code, report, _ = _dropped_sentinel_run(tmp_path, "--allow-unregistered")

  assert code == 0
  entry = report["sentinels"]["a/b"]
  assert entry["base_samples_ns"] == [100.0] * report["repetitions"]
  assert entry["head_samples_ns"] == [100.0] * report["repetitions"]


def test_main_fails_when_no_sentinel_is_comparable(tmp_path, capsys):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"only/base": 1.0})
  _fake_binary(head, {"only/head": 1.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["only/base", "only/head"])
  out = tmp_path / "out.json"
  summary = tmp_path / "summary.md"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--summary", str(summary),
      "--mode", "shadow",
    )
  )

  # An empty overlap still leaves an inconclusive artifact naming every
  # skipped sentinel before the run fails.
  assert code == 1
  report = json.loads(out.read_text())
  assert report["verdict"] == "inconclusive"
  assert report["skipped"] == {
    "only/base": "not registered in the head binary",
    "only/head": "not registered in the base binary",
  }
  text = summary.read_text()
  assert "only/base" in text and "only/head" in text


def test_confirm_report_carries_confidence_and_confirmation_pass(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"a/b": 100.0})
  _fake_binary(head, {"a/b": 150.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["a/b"])
  out = tmp_path / "out.json"
  summary = tmp_path / "summary.md"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--summary", str(summary),
      "--mode", "confirm",
      "--seed", "7",
    )
  )

  assert code == 1
  report = json.loads(out.read_text())
  assert report["confidence"] == 0.95  # single sentinel: no adjustment
  assert report["sentinels"]["a/b"]["confirmation"]["flagged"] is True
  assert "95% CI" in summary.read_text()


def test_nonpositive_samples_fail_closed():
  with pytest.raises(paired_bench.ToolError):
    paired_bench.evaluate_sentinel(
      "s",
      [100.0, 0.0],
      [100.0, 100.0],
      effect_floor=0.08,
      materiality_ns=2.0,
      resamples=100,
      confidence=0.95,
      seed=7,
    )


def test_materiality_uses_the_paired_median_difference():
  # Marginal medians differ by 2500 ns, but the paired per-round
  # differences have median 1500 ns — below a 2000 ns floor.
  base = [1000.0, 1000.0, 2000.0]
  head = [1500.0, 3500.0, 3500.0]

  result = paired_bench.evaluate_sentinel(
    "s",
    base,
    head,
    effect_floor=0.08,
    materiality_ns=2000.0,
    resamples=500,
    confidence=0.95,
    seed=7,
  )

  assert not result.flagged


def test_threshold_metrics_follow_the_gating_convention(tmp_path):
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()
  (thresholds / "a.json").write_text(
    json.dumps(
      {
        "benchmarks": {
          "parallel/pool": {"max_real_time_ns": 5, "max_cpu_time_ns": None},
          "path/search": {"max_real_time_ns": None, "max_cpu_time_ns": 7},
        }
      }
    ),
    encoding="utf-8",
  )

  metrics = paired_bench.load_threshold_metrics(thresholds)

  assert metrics == {"parallel/pool": "real_time", "path/search": "cpu_time"}


def test_suspect_set_sizes_to_the_list_with_metric_lookup(tmp_path):
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()
  (thresholds / "a.json").write_text(
    json.dumps(
      {"benchmarks": {"parallel/pool": {"max_real_time_ns": 5}}}
    ),
    encoding="utf-8",
  )

  sentinels = paired_bench.suspect_sentinels(
    ["parallel/pool", " lab/unlisted ", ""], thresholds
  )

  assert sentinels["parallel/pool"].metric == "real_time"
  assert sentinels["lab/unlisted"].metric == "cpu_time"
  assert len(sentinels) == 2


def test_suspect_lists_are_capped(tmp_path):
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()

  with pytest.raises(paired_bench.ToolError):
    paired_bench.suspect_sentinels(
      [f"b/{i}" for i in range(65)], thresholds
    )


def test_parse_results_converts_time_units():
  payload = {
    "benchmarks": [
      {"name": "a/b", "cpu_time": 5.0, "real_time": 1.0, "time_unit": "us"},
    ]
  }

  values = paired_bench.parse_results(json.dumps(payload), {"a/b": "cpu_time"})

  assert values == {"a/b": 5_000.0}


def test_main_confirms_a_suspect_list_end_to_end(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"fields/x": 100.0, "other/y": 100.0})
  _fake_binary(head, {"fields/x": 150.0, "other/y": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["ignored/sentinel"])
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()
  (thresholds / "f.json").write_text(
    json.dumps({"benchmarks": {"fields/x": {"max_cpu_time_ns": 1}}}),
    encoding="utf-8",
  )
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--suspects", "fields/x",
      "--thresholds-dir", str(thresholds),
      "--json", str(out),
      "--mode", "confirm",
      "--seed", "7",
    )
  )

  assert code == 1
  report = json.loads(out.read_text())
  assert set(report["sentinels"]) == {"fields/x"}
  assert report["sentinels"]["fields/x"]["verdict"] == "regression"


def test_immaterial_scale_suspects_are_not_reported_as_pass(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  # 25 ns baseline: a 40x regression still cannot clear the 2 ns-scaled
  # floor in this config (floor 2000 ns), so "pass" would be a lie.
  _fake_binary(base, {"block/scratch": 25.0})
  _fake_binary(head, {"block/scratch": 1000.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["block/scratch"])
  # Raise the floor to the production value for this scenario.
  config = json.loads(sentinels.read_text())
  config["parameters"]["materiality_floor_ns"] = 2000.0
  sentinels.write_text(json.dumps(config), encoding="utf-8")
  out = tmp_path / "out.json"

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--json", str(out),
      "--mode", "confirm",
      "--seed", "7",
    )
  )

  assert code == 0  # not a confirmed regression, but not a refutation
  report = json.loads(out.read_text())
  assert report["sentinels"]["block/scratch"]["verdict"] == "immaterial-scale"


def test_unavailable_requested_suspects_fail_the_confirmation(tmp_path):
  base = tmp_path / "base_bench"
  head = tmp_path / "head_bench"
  _fake_binary(base, {"fields/x": 100.0})
  _fake_binary(head, {"fields/x": 100.0})
  sentinels = tmp_path / "sentinels.json"
  _sentinel_file(sentinels, ["ignored/sentinel"])
  thresholds = tmp_path / "thresholds"
  thresholds.mkdir()

  code = paired_bench.main(
    (
      "--base-binary", str(base),
      "--head-binary", str(head),
      "--sentinels", str(sentinels),
      "--suspects", "fields/x,fields/renamed",
      "--thresholds-dir", str(thresholds),
      "--mode", "confirm",
    )
  )

  assert code == 1


def test_report_links_the_profiling_protocol():
  result = paired_bench.SentinelResult(
    name="path/x", base_median=100.0, head_median=130.0,
    delta_relative=0.30, ci_low=0.25, ci_high=0.35, flagged=True,
  )

  summary = paired_bench.render_markdown(
    [(result, "regression")], "regression", mode="confirm"
  )

  assert "profiling protocol" in summary
  assert "CONTRIBUTING.md" in summary
  assert "--suspects=path/x" in summary


def test_passing_report_links_protocol_without_suspects():
  result = paired_bench.SentinelResult(
    name="path/x", base_median=100.0, head_median=101.0,
    delta_relative=0.01, ci_low=-0.02, ci_high=0.03, flagged=False,
  )

  summary = paired_bench.render_markdown(
    [(result, "pass")], "pass", mode="shadow"
  )

  assert "profiling protocol" in summary
  assert "--suspects=" not in summary


def test_reproduction_command_names_the_compared_binary():
  result = paired_bench.SentinelResult(
    name="fields/x", base_median=100.0, head_median=130.0,
    delta_relative=0.30, ci_low=0.25, ci_high=0.35, flagged=True,
  )

  summary = paired_bench.render_markdown(
    [(result, "regression")],
    "regression",
    mode="confirm",
    binary="tess_bench_diagnostics",
  )

  assert "build/bench-only/bench/tess_bench_diagnostics \\" in summary
  assert "bench/tess_bench \\" not in summary
