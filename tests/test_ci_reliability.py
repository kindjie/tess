"""CI reliability and workflow-velocity contract tests."""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import textwrap
from pathlib import Path

import pytest


@pytest.fixture(autouse=True)
def isolate_git_repository_environment(monkeypatch):
  # Several tests run git in scratch repositories. When this file runs from
  # a Git hook, the inherited GIT_DIR and GIT_INDEX_FILE would point those
  # commands at the committing checkout, and inherited user configuration
  # (commit signing) would make them depend on the developer's machine.
  names = subprocess.check_output(
    ["git", "rev-parse", "--local-env-vars"], text=True
  ).splitlines()
  for name in names:
    monkeypatch.delenv(name, raising=False)
  monkeypatch.setenv("GIT_CONFIG_GLOBAL", os.devnull)
  monkeypatch.setenv("GIT_CONFIG_NOSYSTEM", "1")


def _job_body(workflow: str, job_id: str) -> str:
  body = workflow.split(f"  {job_id}:\n", 1)[1]
  following = re.search(r"^  [a-z0-9][a-z0-9_-]*:$", body, flags=re.M)
  return body[: following.start()] if following else body


_STEP_SCRIPT = re.compile(
  r"^        run: (?:python3 )?(tools/ci_[a-z0-9_]+\.(?:sh|py))$", re.M
)


def _with_step_scripts(text: str) -> str:
  """Append each tools/ci_* script that a step in `text` runs whole.

  Long run blocks live in those scripts, so a check of a job's commands
  must read them too.
  """
  root = Path(__file__).resolve().parents[1]
  scripts = _STEP_SCRIPT.findall(text)
  return text + "".join("\n" + (root / s).read_text() for s in scripts)


def _workflow_run_source(source: str) -> str:
  lines = source.splitlines()
  assert all(not line or line.startswith("          ") for line in lines)
  return "\n".join(line.removeprefix("          ") for line in lines)


def _recovery_block(workflow: str, job_id: str) -> str:
  job = _job_body(workflow, job_id)
  start = "# CI_RECOVERY_BLOCK_BEGIN\n"
  end = "# CI_RECOVERY_BLOCK_END"
  assert job.count(start) == 1
  assert job.count(end) == 1
  return _workflow_run_source(job.split(start, 1)[1].split(end, 1)[0])


def test_generic_example_smokes_use_cheap_traffic_checks():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  traffic_targets = {
    "tess_web_traffic_model",
    "tess_web_traffic_diagnostics_model",
  }

  for job_id, step_name in (
    ("dev", "Example smoke"),
    ("no-exceptions", "Run exception-free examples"),
  ):
    job = _job_body(workflow, job_id)
    smoke = job.split(f"      - name: {step_name}\n", 1)[1].split(
      "\n      - name:", 1
    )[0]
    assert "--self-check-smoke" in smoke
    assert all(target in smoke for target in traffic_targets)
    assert "case \"$(basename \"$example\")\"" in smoke

  no_exceptions = _job_body(workflow, "no-exceptions")
  smoke = no_exceptions.split(
    "      - name: Run exception-free examples\n", 1
  )[1].split("\n      - name:", 1)[0]
  examples = (root / "examples" / "CMakeLists.txt").read_text()
  declared = re.findall(
    r"^\s*add_executable\(\s*(tess_[A-Za-z0-9_]+)(?=\s|\))",
    examples,
    flags=re.M,
  )
  optional = set()
  for option in ("TESS_ENABLE_ENTT", "TESS_ENABLE_FLECS"):
    block = examples.split(f"if({option})", 1)[1].split("endif()", 1)[0]
    optional.update(
      re.findall(r"add_executable\((tess_[A-Za-z0-9_]+)", block)
    )
  expected = re.findall(r'test \"\$ran\" -eq ([0-9]+)', smoke)
  assert optional == {"tess_entt_pawns", "tess_flecs_pawns"}
  assert expected == [str(len(declared) - len(optional))]


def _ci_recovery_issue(
  issue: dict[str, object],
  timeline: list[dict[str, object]],
  run_id: int = 1234,
  run_attempt: int = 2,
) -> str:
  """Execute the reporter's exact recovery-ownership classifier."""
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  start = "# CI_RECOVERY_CLASSIFIER_BEGIN\n"
  end = "# CI_RECOVERY_CLASSIFIER_END"
  assert start in reporter
  source = _workflow_run_source(
    reporter.split(start, 1)[1].split(end, 1)[0]
  )
  result = subprocess.run(
    (sys.executable, "-c", source),
    input=json.dumps({"issue": issue, "timeline": timeline}),
    check=True,
    capture_output=True,
    text=True,
    env={
      **os.environ,
      "SOURCE_RUN_ID": str(run_id),
      "SOURCE_RUN_ATTEMPT": str(run_attempt),
    },
  )
  return result.stdout.strip()


def _bot_report(
  *,
  run_id: int = 1234,
  attempt: int = 1,
  created_at: str = "2026-08-19T12:00:00Z",
) -> dict[str, object]:
  return {
    "event": "commented",
    "body": (
      f"<!-- tess-ci-report run_id={run_id} attempt={attempt} -->\n"
      "CI push run attempt 1 failed."
    ),
    "created_at": created_at,
    "updated_at": created_at,
    "user": {"login": "github-actions[bot]"},
  }


def test_ci_failure_reporter_reconciles_only_owned_same_run_issue():
  report = _bot_report()
  issue = {
    "number": 218,
    "state": "OPEN",
    "updatedAt": report["updated_at"],
  }

  assert _ci_recovery_issue(issue, [report]) == "218"
  assert _ci_recovery_issue(issue, [report], run_id=9999) == ""
  assert _ci_recovery_issue(issue, [report], run_attempt=1) == ""


@pytest.mark.parametrize(
  "mutation",
  (
    "human-comment",
    "edited-report",
    "reopened",
    "malformed-marker",
    "same-attempt",
    "body-edit",
  ),
)
def test_ci_failure_reporter_preserves_non_owned_issue_activity(mutation):
  report = _bot_report()
  issue = {
    "number": 218,
    "state": "OPEN",
    "updatedAt": report["updated_at"],
  }
  timeline = [report]
  later = "2026-08-19T12:01:00Z"
  if mutation == "human-comment":
    timeline.append({
      **_bot_report(created_at=later),
      "user": {"login": "maintainer"},
    })
    issue["updatedAt"] = later
  elif mutation == "edited-report":
    report["updated_at"] = later
    issue["updatedAt"] = later
  elif mutation == "reopened":
    timeline.append({"event": "reopened", "created_at": later})
    issue["updatedAt"] = later
  elif mutation == "malformed-marker":
    report["body"] = "CI failed without an ownership marker"
  elif mutation == "same-attempt":
    report["body"] = str(report["body"]).replace("attempt=1", "attempt=2")
  elif mutation == "body-edit":
    issue["updatedAt"] = later

  assert _ci_recovery_issue(issue, timeline) == ""


def test_ci_failure_reporter_recovery_is_fail_closed_and_rechecked():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  completion_workflow = (
    root / ".github/workflows/ci-failure-recovery.yml"
  ).read_text()
  completion = _job_body(completion_workflow, "reconcile")

  assert "github.run_attempt > 1" in reporter
  assert "has_unresolved=" in reporter
  assert '.result == "failure" or .result == "cancelled"' in reporter
  assert "<!-- tess-ci-report run_id=${GITHUB_RUN_ID}" in reporter
  for source, expression in (
    ("SOURCE_RUN_ID", "github.run_id"),
    ("SOURCE_RUN_ATTEMPT", "github.run_attempt"),
    ("SOURCE_RUN_URL", "github.server_url"),
  ):
    assert f"{source}:" in reporter
    assert expression in reporter
  assert reporter.count("CI_RECOVERY_CLASSIFIER_BEGIN") == 1
  assert completion.count("CI_RECOVERY_CLASSIFIER_BEGIN") == 1
  assert _recovery_block(workflow, "report-failure") == _recovery_block(
    completion_workflow, "reconcile"
  )

  for recovery in (reporter, completion):
    assert '--json number,state,updatedAt' in recovery
    assert '[ "$issue_count" -eq 1 ] || return 0' in recovery
    assert recovery.count("/timeline?per_page=100") == 1
    assert "owned_issue=$(read_owned_issue)" in recovery
    assert "final_issue=$(read_owned_issue)" in recovery
    assert recovery.index("# Final read") < recovery.index(
      "gh issue close"
    )
    assert "--paginate --slurp" in recovery
    close = recovery.split("gh issue close", 1)[1].split("exit 0", 1)[0]
    assert "||" not in close
    assert "SOURCE_RUN_ATTEMPT" in close
    assert "SOURCE_RUN_URL" in close


def test_ci_completion_recovery_covers_failed_job_only_reruns():
  root = Path(__file__).resolve().parents[1]
  workflows = tuple((root / ".github" / "workflows").glob("*.yml"))
  names = []
  for path in workflows:
    match = re.search(r"^name: (.+)$", path.read_text(), flags=re.M)
    assert match is not None, path
    names.append(match.group(1))
  assert names.count("CI") == 1

  workflow = (root / ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  recovery = (
    root / ".github/workflows/ci-failure-recovery.yml"
  ).read_text()
  trigger = recovery.split("on:\n", 1)[1].split("\n\n", 1)[0]
  assert trigger == (
    "  workflow_run:\n"
    "    workflows: [CI]\n"
    "    branches: [main]\n"
    "    types: [completed]"
  )
  permissions = recovery.split("permissions:\n", 1)[1].split("\n\n", 1)[0]
  assert permissions == "  actions: read\n  issues: write"
  jobs = recovery.split("jobs:\n", 1)[1]
  assert re.findall(r"^  ([a-z0-9-]+):$", jobs, flags=re.M) == ["reconcile"]

  completion = _job_body(recovery, "reconcile")
  condition = completion.split("if: >-\n", 1)[1].split("runs-on:", 1)[0]
  assert " ".join(condition.split()) == (
    "${{ github.event.workflow_run.event != 'pull_request' && "
    "github.event.workflow_run.head_repository.full_name == "
    "github.repository && github.event.workflow_run.head_branch == 'main' "
    "&& github.event.workflow_run.run_attempt > 1 && "
    "github.event.workflow_run.conclusion == 'success' }}"
  )
  assert len(re.findall(r"^      - ", completion, flags=re.M)) == 1
  assert completion.count("        run: |\n") == 1
  assert "actions/checkout" not in completion
  assert "actions/download-artifact" not in completion
  assert "actions/cache" not in completion
  assert "uses:" not in completion
  assert "secrets" not in completion
  assert "tools/" not in completion
  assert "GITHUB_WORKSPACE" not in completion
  assert "github.workspace" not in completion

  for source, expression in (
    ("SOURCE_RUN_ID", "github.event.workflow_run.id"),
    ("SOURCE_RUN_ATTEMPT", "github.event.workflow_run.run_attempt"),
    ("SOURCE_RUN_URL", "github.event.workflow_run.html_url"),
  ):
    assert f"{source}: ${{{{ {expression} }}}}" in completion
  script = completion.split("        run: |\n", 1)[1]
  assert "${{" not in script
  assert "GITHUB_RUN_ID" not in script
  assert "GITHUB_RUN_ATTEMPT" not in script

  for job in (reporter, recovery):
    assert "group: ci-failure-report" in job
    assert "queue: max" in job


def test_ci_setup_tools_are_pinned_bounded_and_used_without_apt_ccache():
  root = Path(__file__).resolve().parents[1]
  lock = json.loads((root / "ci" / "tools.lock.json").read_text())
  workflows = tuple((root / ".github" / "workflows").glob("*.yml"))
  workflow_text = "\n".join(path.read_text() for path in workflows)
  installer = (root / "tools" / "install_ci_ccache.sh").read_text()
  apt = (root / "tools" / "ci_apt_install.sh").read_text()
  stats = (root / "tools" / "report_ccache_stats.sh").read_text()

  assert lock["ccache"] == {
    "version": "4.13.6",
    "linux_x86_64": (
      "https://github.com/ccache/ccache/releases/download/v4.13.6/"
      "ccache-4.13.6-linux-x86_64-musl-static.tar.xz"
    ),
    "sha256": (
      "156ec57c5198cc849d92834023d09910b83dc5504c6cf405d09e6ae7b208a3e5"
    ),
  }
  for option in (
    "--proto '=https'",
    "--proto-redir '=https'",
    "--retry-all-errors",
    "--connect-timeout",
    "--max-time",
    "--retry-max-time",
    "sha256sum --check --strict",
    "ccache version $version",
  ):
    assert option in installer
  assert '\"$(uname -s):$(uname -m)\"' in installer
  assert "Linux:x86_64" in installer
  assert 'echo "$bin_dir" >> "$github_path"' in installer

  for option in (
    "Acquire::Retries=3",
    "Acquire::http::Timeout=30",
    "Acquire::https::Timeout=30",
    "Acquire::Languages=none",
    "--no-install-recommends",
  ):
    assert option in apt
  with_scripts = _with_step_scripts(workflow_text)
  assert "apt-get update || true" not in with_scripts
  assert not re.search(r"apt-get install[^\n]*\bccache\b", with_scripts)
  assert workflow_text.count("tools/install_ci_ccache.sh") >= 13
  assert "command -v ccache" in stats
  assert "ccache --show-stats" in stats
  assert "tools/report_ccache_stats.sh" in workflow_text


def _write_executable(path: Path, source: str) -> None:
  path.write_text(source)
  path.chmod(0o755)


def _ccache_installer_fixture(tmp_path: Path, digest: str):
  root = Path(__file__).resolve().parents[1]
  fake_bin = tmp_path / "bin"
  fake_bin.mkdir()
  payload = tmp_path / "payload"
  payload.write_bytes(b"pinned ccache fixture")
  lock = tmp_path / "tools.lock.json"
  lock.write_text(json.dumps({
    "ccache": {
      "version": "4.13.6",
      "linux_x86_64": "https://example.invalid/ccache.tar.xz",
      "sha256": digest,
    }
  }))
  _write_executable(
    fake_bin / "uname",
    '#!/bin/sh\n[ "$1" = -s ] && echo Linux || echo x86_64\n',
  )
  _write_executable(
    fake_bin / "curl",
    """#!/bin/sh
if [ "${FAKE_CURL_FAIL:-0}" = 1 ]; then exit 9; fi
while [ "$#" -gt 0 ]; do
  if [ "$1" = --output ]; then cp "$FAKE_PAYLOAD" "$2"; exit 0; fi
  shift
done
exit 8
""",
  )
  _write_executable(
    fake_bin / "tar",
    """#!/bin/sh
if [ "${FAKE_TAR_FAIL:-0}" = 1 ]; then exit 7; fi
while [ "$#" -gt 0 ]; do
  if [ "$1" = --directory ]; then destination=$2; shift; fi
  shift
done
printf '%s\n' '#!/bin/sh' \
  'echo "ccache version ${FAKE_CCACHE_VERSION:-4.13.6}"' \
  > "$destination/ccache"
chmod +x "$destination/ccache"
    """,
  )
  _write_executable(
    fake_bin / "sha256sum",
    "#!/bin/sh\nexec /usr/bin/shasum -a 256 -c\n",
  )
  env = {
    **os.environ,
    "PATH": f"{fake_bin}:{os.environ['PATH']}",
    "FAKE_PAYLOAD": str(payload),
  }
  command = (
    root / "tools" / "install_ci_ccache.sh",
    lock,
    tmp_path / "install",
    tmp_path / "github-path",
  )
  return command, env


@pytest.mark.parametrize(
  ("env_key", "digest"),
  (
    ("FAKE_CURL_FAIL", None),
    ("BAD_DIGEST", "0" * 64),
    ("FAKE_TAR_FAIL", None),
    ("FAKE_CCACHE_VERSION", None),
  ),
)
def test_ci_ccache_installer_fails_closed(tmp_path, env_key, digest):
  import hashlib

  payload_digest = hashlib.sha256(b"pinned ccache fixture").hexdigest()
  command, env = _ccache_installer_fixture(
    tmp_path, digest or payload_digest
  )
  if env_key == "FAKE_CCACHE_VERSION":
    env[env_key] = "4.13.5"
  elif env_key != "BAD_DIGEST":
    env[env_key] = "1"

  result = subprocess.run(command, env=env, capture_output=True, text=True)

  assert result.returncode != 0


def test_ci_ccache_installer_accepts_verified_binary(tmp_path):
  import hashlib

  digest = hashlib.sha256(b"pinned ccache fixture").hexdigest()
  command, env = _ccache_installer_fixture(tmp_path, digest)

  subprocess.run(command, env=env, check=True)

  path = tmp_path / "github-path"
  assert path.read_text().strip() == str(tmp_path / "install" / "bin")


def test_ci_ccache_installer_rejects_unsupported_host(tmp_path):
  root = Path(__file__).resolve().parents[1]
  fake_bin = tmp_path / "bin"
  fake_bin.mkdir()
  _write_executable(
    fake_bin / "uname",
    '#!/bin/sh\n[ "$1" = -s ] && echo Darwin || echo arm64\n',
  )
  result = subprocess.run(
    (
      root / "tools" / "install_ci_ccache.sh",
      root / "ci" / "tools.lock.json",
      tmp_path / "install",
      tmp_path / "github-path",
    ),
    env={**os.environ, "PATH": f"{fake_bin}:{os.environ['PATH']}"},
    capture_output=True,
    text=True,
  )

  assert result.returncode != 0
  assert "Linux x86_64 only" in result.stderr


def test_ci_apt_helper_forwards_options_and_failures(tmp_path):
  root = Path(__file__).resolve().parents[1]
  fake_bin = tmp_path / "bin"
  fake_bin.mkdir()
  log = tmp_path / "sudo.log"
  _write_executable(
    fake_bin / "sudo",
    """#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_SUDO_LOG"
case "$*" in
  *"$FAKE_SUDO_FAIL"*) exit 6 ;;
esac
""",
  )
  base_env = {
    **os.environ,
    "PATH": f"{fake_bin}:{os.environ['PATH']}",
    "FAKE_SUDO_LOG": str(log),
    "FAKE_SUDO_FAIL": "unused",
  }
  command = (root / "tools" / "ci_apt_install.sh", "libc++-dev")

  subprocess.run(command, env=base_env, check=True)
  calls = log.read_text()
  assert calls.count("Acquire::Retries=3") == 2
  assert "apt-get" in calls
  assert " update" in calls
  assert " install --no-install-recommends -y libc++-dev" in calls

  for stage in ("update", "install"):
    env = {**base_env, "FAKE_SUDO_FAIL": stage}
    result = subprocess.run(command, env=env)
    assert result.returncode == 6


def test_ccache_stats_cleanup_distinguishes_missing_and_broken(tmp_path):
  root = Path(__file__).resolve().parents[1]
  script = root / "tools" / "report_ccache_stats.sh"
  bash = shutil.which("bash")
  assert bash is not None
  missing_bin = tmp_path / "missing-bin"
  missing_bin.mkdir()
  missing_path = str(missing_bin)
  assert {"/usr/bin", "/bin"}.isdisjoint(
    missing_path.split(os.pathsep)
  )
  assert missing_path != os.environ["PATH"]
  missing = subprocess.run(
    (bash, script),
    env={**os.environ, "PATH": missing_path},
    capture_output=True,
    text=True,
  )
  assert missing.returncode == 0
  assert "was not installed" in missing.stdout

  fake_bin = tmp_path / "bin"
  fake_bin.mkdir()
  _write_executable(fake_bin / "ccache", "#!/bin/sh\nexit 7\n")
  broken_path = str(fake_bin)
  assert {"/usr/bin", "/bin"}.isdisjoint(
    broken_path.split(os.pathsep)
  )
  assert broken_path != os.environ["PATH"]
  broken = subprocess.run(
    (bash, script),
    env={**os.environ, "PATH": broken_path},
  )
  assert broken.returncode == 7


def test_runner_image_tools_are_verified_instead_of_reinstalled():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  portable = (
    root / ".github" / "workflows" / "portable-headers-release.yml"
  ).read_text()
  advisory = (
    root / ".github" / "workflows" / "advisory.yml"
  ).read_text()

  floors = _job_body(workflow, "release-linux-floors")
  fuzz = _job_body(workflow, "release-fuzz")
  gcc = _job_body(workflow, "gcc")
  quality = _job_body(workflow, "quality")
  tidy = _job_body(workflow, "tidy-diff")
  assert "apt-get" not in floors
  assert "ninja --version" in floors
  assert "clang version 16" in floors
  assert "${{ matrix.version }}" in gcc
  assert "-dumpversion" in gcc
  assert "apt-get" not in fuzz
  assert "clang version 16" in fuzz
  assert "apt-get" not in portable
  assert "clang version 16" in portable
  assert "g++-12" in portable
  for body in (quality, tidy, advisory):
    assert "apt-get install" not in body or "clang-tidy-18" not in body
    assert "clang-tidy-18 --version" in body


def test_advisory_clang_tidy_can_finish_within_its_limit():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github" / "workflows" / "ci.yml").read_text()
  advisory = (root / ".github" / "workflows" / "advisory.yml").read_text()
  quality = _job_body(workflow, "quality")

  def enabled_checks(config: str) -> set[str]:
    text = (root / config).read_text()
    checks = text.split("Checks: >\n", 1)[1].split("WarningsAsErrors:", 1)[0]
    return {item.strip() for item in checks.split(",") if item.strip()}

  def time_limit(job: str) -> int:
    match = re.search(r"^    timeout-minutes: (\d+)$", job, flags=re.M)
    assert match is not None
    return int(match.group(1))

  # The advisory profile analyzes the same targets with a superset of the
  # required checks, so it needs at least the required sweep's parallelism
  # and time limit. A serial build under a lower limit was cancelled every
  # week: it reported nothing and, being cancelled, never saved its cache.
  required = enabled_checks(".clang-tidy")
  disabled = {check for check in required if check.startswith("-")}
  assert required - disabled <= enabled_checks(".clang-tidy-advisory")
  assert (
    '        run: cmake --build --preset "${{ matrix.preset }}" '
    "--parallel 4\n" in quality
  )
  assert (
    "        run: cmake --build --preset dev-clang-tidy-advisory "
    "--parallel 4\n" in advisory
  )
  assert time_limit(advisory) >= time_limit(quality)


def test_full_matrix_is_scheduled_or_dispatched_not_repeated_on_push():
  workflow = (Path(__file__).resolve().parents[1] /
              '.github/workflows/ci.yml').read_text()
  for name in ('macos', 'release-linux-floors', 'release-macos-floor',
               'release-windows-floor', 'release-cmake-floor'):
    condition = _job_body(workflow, name).split('runs-on:', 1)[0]
    assert "github.event_name == 'schedule'" in condition
    assert "github.event_name == 'workflow_dispatch'" in condition
    assert "github.event_name != 'pull_request'" not in condition
  gate = _job_body(workflow, 'ci-gate')
  assert '[ "$EVENT_NAME" = schedule ]' in gate
  assert '[ "$EVENT_NAME" = workflow_dispatch ]' in gate
  assert 'needs.macos.result' in gate
  baseline = _job_body(workflow, 'bench-baselines')
  assert "github.event_name == 'push'" in baseline


@pytest.fixture
def advisory_workflow():
  root = Path(__file__).resolve().parents[1]
  return (root / ".github/workflows/advisory.yml").read_text()


def test_advisory_reporter_is_scoped(advisory_workflow):
  header = advisory_workflow.split("\njobs:", 1)[0]
  assert re.search(r"^permissions:\n  contents: read\n\n", header, re.M)
  assert re.search(r"^  report-failure:$", advisory_workflow, re.M)
  reporter = _job_body(advisory_workflow, "report-failure")
  assert re.search(r"^    permissions:\n      issues: write\n\n",
                   reporter, re.M)
  condition = " ".join(re.search(
    r"^    if: (.*?)(?=^    [a-z-]+:)", reporter, re.M | re.S
  )[1].split()).removeprefix(">- ")
  assert condition == (
    "${{ !cancelled() && github.ref == 'refs/heads/main' && "
    "(github.event_name == 'schedule' || "
    "github.event_name == 'workflow_dispatch') }}"
  )
  assert "    needs: [clang-tidy]\n" in reporter
  assert (
    "    concurrency:\n      group: advisory-failure-report\n"
    "      queue: max\n"
  ) in reporter
  assert "uses:" not in reporter
  for binding in (
    "GH_TOKEN: ${{ github.token }}",
    "ANALYSIS_RESULT: ${{ needs.clang-tidy.result }}",
    "RUN_URL: ${{ github.server_url }}/${{ github.repository }}"
    "/actions/runs/${{ github.run_id }}",
  ):
    assert f"          {binding}\n" in reporter
  assert "    steps:\n      - name:" in reporter
  assert reporter.count("      - name:") == 1


def test_advisory_build_times_out_before_its_job(advisory_workflow):
  root = Path(__file__).resolve().parents[1]
  quality = _job_body(
    (root / ".github/workflows/ci.yml").read_text(), "quality"
  )
  required = re.search(r"^    timeout-minutes: (\d+)$", quality, re.M)
  job = _job_body(advisory_workflow, "clang-tidy")
  job_minutes = re.search(r"^    timeout-minutes: (\d+)$", job, re.M)
  step = job.split("      - name: Build with bounded parallelism\n", 1)[1]
  step = step.split("\n      - ", 1)[0]
  step_minutes = re.search(r"^        timeout-minutes: (\d+)$", step, re.M)
  assert step_minutes, "the build step needs a reportable timeout"
  # The build alone keeps the required sweep's whole allowance, and the
  # step expires first so a slow sweep concludes as a reportable failure.
  assert int(required[1]) <= int(step_minutes[1]) < int(job_minutes[1])


@pytest.mark.parametrize(
  ("result", "issues", "expected"),
  (
    ("failure", (), ("label create", "issue list", "issue create")),
    ("failure", (42,), ("label create", "issue list", "issue comment")),
    ("failure", (42, 17), ("label create", "issue list", "issue comment")),
    ("success", (42, 17), ("issue list", "issue close")),
    ("success", (), ("issue list",)),
    ("cancelled", (), ("label create", "issue list", "issue create")),
    ("cancelled", (42,), ("label create", "issue list", "issue comment")),
    ("skipped", (42,), ()),
  ),
  ids=("create", "comment", "comment-oldest", "close-oldest", "no-open-issue",
       "ceiling-create", "ceiling-comment", "skipped"),
)
def test_advisory_reporter_runs_with_stub_gh(
  advisory_workflow, tmp_path, result, issues, expected
):
  assert re.search(r"^  report-failure:$", advisory_workflow, re.M)
  reporter = _job_body(advisory_workflow, "report-failure")
  source = _workflow_run_source(reporter.split("        run: |\n", 1)[1])

  log = tmp_path / "calls.jsonl"
  stub_bin = tmp_path / "bin"
  stub_bin.mkdir()
  stub_home = tmp_path / "home"
  stub_home.mkdir()
  system_path = "/usr/bin:/bin"
  _write_executable(
    stub_bin / "gh",
    f"""#!{sys.executable}
import json
import os
import sys

args = sys.argv[1:]
with open(os.environ["STUB_LOG"], "a") as log:
  print(json.dumps(args), file=log)
if args[:2] == ["issue", "list"]:
  assert args[args.index("--search") + 1] == "sort:created-asc"
  assert args[args.index("--limit") + 1] == "1"
  assert args[args.index("--json") + 1] == "number"
  assert args[args.index("--jq") + 1] == ".[].number"
  issues = json.loads(os.environ["STUB_ISSUES"])
  if issues:
    print(issues[-1])
""",
  )
  stub_path = f"{stub_bin}:{system_path}"
  assert shutil.which("gh", path=stub_path) == str(stub_bin / "gh")
  repository = "example/project"
  run_url = "https://github.example/example/project/actions/runs/123"
  subprocess.run(
    ("/bin/bash", "--noprofile", "--norc", "-eo", "pipefail", "-c", source),
    check=True,
    capture_output=True,
    text=True,
    env={
      "PATH": stub_path,
      "HOME": str(stub_home),
      "GITHUB_REPOSITORY": repository,
      "ANALYSIS_RESULT": result,
      "RUN_URL": run_url,
      "STUB_LOG": str(log),
      "STUB_ISSUES": json.dumps(issues),
    },
  )

  calls = [json.loads(line) for line in log.read_text().splitlines()] \
    if log.exists() else []
  assert tuple(" ".join(args[:2]) for args in calls) == expected
  for args in calls:
    assert args[args.index("--repo") + 1] == repository
    match args[:2]:
      case ["label", "create"]:
        assert args[2] == "advisory-failure"
        assert "--force" in args
      case ["issue", "list"]:
        assert args[args.index("--label") + 1] == "advisory-failure"
        assert args[args.index("--state") + 1] == "open"
      case ["issue", "create"]:
        assert args[args.index("--title") + 1] == (
          "Advisory analysis failing on main"
        )
        assert args[args.index("--label") + 1] == "advisory-failure"
        assert "clang-tidy" in args[args.index("--body") + 1]
        assert run_url in args[args.index("--body") + 1]
        assert result in args[args.index("--body") + 1]
      case ["issue", "comment"]:
        assert args[2] == str(issues[-1])
        assert "clang-tidy" in args[args.index("--body") + 1]
        assert run_url in args[args.index("--body") + 1]
        assert result in args[args.index("--body") + 1]
      case ["issue", "close"]:
        assert args[2] == str(issues[-1])
        assert run_url in args[args.index("--comment") + 1]


def _reporter_jq(reporter: str, assignment: str) -> str:
  """Return the jq program assigned to one reporter shell variable."""
  match = re.search(
    rf"{assignment}=\$\(printf '%s' \"\$JOB_RESULTS\" \| (?:\\\n\s*)?"
    r"jq -r '(?P<program>.*?)'\)",
    reporter,
    flags=re.S,
  )
  assert match is not None, assignment
  return match.group("program")


def _run_jq(program: str, payload: dict[str, object]) -> str:
  jq = shutil.which("jq")
  if jq is None:
    pytest.skip("jq is not installed")
  result = subprocess.run(
    (jq, "-r", program),
    input=json.dumps(payload),
    check=True,
    capture_output=True,
    text=True,
  )
  return result.stdout.strip()


def test_ci_failure_reporter_runs_when_a_job_only_timed_out():
  # A job that exceeds timeout-minutes concludes "cancelled". A run whose
  # only problem is such a job (a release or advisory job, which leaves
  # ci-gate green) must still reach the reporter and name the job.
  workflow = (Path(__file__).resolve().parents[1] /
              ".github/workflows/ci.yml").read_text()
  reporter = _job_body(workflow, "report-failure")
  condition = reporter.split("    needs:\n", 1)[0]
  assert "contains(needs.*.result, 'failure')" in condition
  assert "contains(needs.*.result, 'cancelled')" in condition

  results = {
    "dev": {"result": "success"},
    "ci-gate": {"result": "success"},
    "release-fuzz": {"result": "cancelled"},
    "bench-baselines": {"result": "cancelled"},
  }
  cancelled = _run_jq(_reporter_jq(reporter, "cancelled"), results)
  assert cancelled == "bench-baselines, release-fuzz"
  assert "Cancelled or timed-out jobs: ${cancelled:-none}" in reporter

  # With nothing failed, ci-gate is named only when it actually failed.
  gate = _run_jq(_reporter_jq(reporter, "gate_result"), results)
  assert gate == "success"
  fallback = reporter.split('if [ "$superseded" = true ]', 1)[1]
  assert '[ "$gate_result" = failure ] || failed=none' in fallback


def test_pull_request_builds_and_tests_use_the_runner_core_count():
  # Without a level, the Makefile and Visual Studio generators build one
  # job at a time and CTest runs one test at a time. A bare --parallel
  # overrides the level and means unbounded make -j on Linux.
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  use = "      - uses: ./.github/actions/runner-parallelism\n"
  for job in (
    "dev", "gcc", "gcc-release", "libcxx", "no-exceptions", "quality",
    "macos", "windows", "windows-noexceptions", "release-linux-floors",
    "release-macos-floor", "release-windows-floor",
  ):
    body = _job_body(workflow, job)
    assert "PARALLEL_LEVEL" not in _with_step_scripts(body), job
    steps = body.split("\n      - ")
    assert steps[1].startswith("name: Check out"), job
    assert steps[2].strip() == use.strip()[2:], job
  assert re.search(
    r"--parallel\s*(\\\n|\n)", _with_step_scripts(workflow)
  ) is None
  for job in ("quality", "macos"):
    test = _job_body(workflow, job).split("      - name: Test\n", 1)[1]
    assert (
      "${{ endsWith(matrix.preset, 'san') && '-j 2' || '' }}"
      in test.split("\n      - name:", 1)[0]
    ), job

  # Benchmark timing stays serial.
  bench = _job_body(workflow, "bench")
  assert "PARALLEL_LEVEL" not in bench and use not in bench
  assert "cmake --build --preset bench --parallel 1" in bench


def test_runner_parallelism_caps_the_core_count(tmp_path):
  if shutil.which("bash") is None:
    pytest.skip("bash is required")
  root = Path(__file__).resolve().parents[1]
  action = (root / ".github/actions/runner-parallelism/action.yml").read_text()
  script = textwrap.dedent(action.split("      run: |\n", 1)[1])
  bin_dir = tmp_path / "bin"
  bin_dir.mkdir()
  results = {}
  for cores in ("2", "16"):
    (bin_dir / "nproc").write_text(f"#!/bin/sh\necho {cores}\n")
    (bin_dir / "nproc").chmod(0o755)
    env_file = tmp_path / f"env-{cores}"
    subprocess.run(
      ("bash", "-e", "-c", script), check=True, capture_output=True,
      env={**os.environ, "PATH": f"{bin_dir}:{os.environ['PATH']}",
           "CAP": "4", "GITHUB_ENV": str(env_file)},
    )
    results[cores] = env_file.read_text()
  assert results == {
    "2": "CMAKE_BUILD_PARALLEL_LEVEL=2\nCTEST_PARALLEL_LEVEL=2\n",
    "16": "CMAKE_BUILD_PARALLEL_LEVEL=4\nCTEST_PARALLEL_LEVEL=4\n",
  }


def test_tests_that_need_the_runner_alone_run_serially():
  # Alone under TSan on a hosted runner, each of these took 60 per cent or
  # more of its 60 s timeout; parallel CTest must not share cores with
  # them. Shorter cases, including the canonical colony run (49 per cent),
  # share the runner.
  root = Path(__file__).resolve().parents[1]
  examples = (root / "examples" / "CMakeLists.txt").read_text()
  serial = re.findall(
    r"  set_tests_properties\(\n    (\w+)\n    PROPERTIES\n"
    r"((?:      [^\n]*\n)+)",
    examples,
  )
  assert sorted(name for name, body in serial if "RUN_SERIAL TRUE" in body) == [
    "tess_web_colony_endpoint_crosscut_guard",
    "tess_web_colony_incremental_wall_spread",
    "tess_web_tower_reroute",
  ]
  tests = (root / "tests" / "CMakeLists.txt").read_text()
  assert re.findall(r"SERIAL_CASES ([\w.]+)\n", tests) == [
    "EscalationSubstrate.AdversarialT1"
  ]
  source = (root / "tests" / "tess_escalation_test.cc").read_text()
  assert "TEST(EscalationSubstrate, name)" in source
  assert "TESS_SUBSTRATE_TEST(AdversarialT1," in source


def test_serial_cases_apply_to_exactly_the_named_discovered_case(tmp_path):
  # Runs the repository's tess_discover_tests against a stand-in discovery
  # that, like GoogleTest's PRE_TEST mode, adds cases from an include file.
  if shutil.which("cmake") is None or shutil.which("ctest") is None:
    pytest.skip("cmake and ctest are required")
  root = Path(__file__).resolve().parents[1]
  tests = (root / "tests" / "CMakeLists.txt").read_text()
  helper = tests[tests.index("function(tess_discover_tests target)"):]
  helper = helper[:helper.index("endfunction()") + len("endfunction()")]
  project = tmp_path / "src"
  project.mkdir()
  (project / "CMakeLists.txt").write_text(
    "cmake_minimum_required(VERSION 3.25)\n"
    "project(serial LANGUAGES NONE)\n"
    "enable_testing()\n"
    "function(gtest_discover_tests target)\n"
    '  set(file "${CMAKE_CURRENT_BINARY_DIR}/${target}_discovered.cmake")\n'
    "  file(WRITE \"${file}\"\n"
    '    "add_test(Suite.Short \\"${CMAKE_COMMAND}\\" -E true)\\n"\n'
    '    "add_test(Suite.Long \\"${CMAKE_COMMAND}\\" -E true)\\n")\n'
    "  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "
    '"${file}")\n'
    "endfunction()\n"
    f"{helper}\n"
    "tess_discover_tests(stand_in SERIAL_CASES Suite.Long)\n"
  )
  build = tmp_path / "build"
  subprocess.run(
    ("cmake", "-S", str(project), "-B", str(build)),
    check=True, capture_output=True,
  )
  listed = subprocess.run(
    ("ctest", "--test-dir", str(build), "--show-only=json-v1"),
    check=True, capture_output=True, text=True,
  )
  serial = {
    test["name"]: any(
      prop["name"] == "RUN_SERIAL" and prop["value"]
      for prop in test.get("properties", [])
    )
    for test in json.loads(listed.stdout)["tests"]
  }
  assert serial == {"Suite.Short": False, "Suite.Long": True}


def test_windows_release_runs_every_allocation_injection_suite():
  # Checked-iterator Debug builds disable allocation-failure injection, so
  # the Release step is the only MSVC coverage of these contracts. Derive
  # the suites from the sources that gate on injection support.
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  windows = _job_body(workflow, "windows")
  build = windows.split(
    "      - name: Build allocation-failure tests without checked iterators\n",
    1,
  )[1].split("\n      - name:", 1)[0]
  run = windows.split(
    "      - name: Test allocation-failure contracts without checked "
    "iterators\n",
    1,
  )[1].split("\n      - name:", 1)[0]
  gated = sorted(
    path.stem
    for path in (root / "tests").glob("tess_*_test.cc")
    if "allocation_failure_injection_supported()" in path.read_text()
  )
  assert len(gated) >= 8, gated
  for target in gated:
    assert re.search(rf"\b{target}\b", build), target
  assert "--no-tests=error" in run
  assert "***Skipped" in run
  # Every gated suite must survive the actual selection.
  suites = re.search(r"suites=\(([^)]*)\)", run).group(1).split()
  assert sorted(f"tess_{name}_test" for name in suites) == gated
  assert 'required+=(--require-label "tess_${suite}_test")' in run
  assert '"${required[@]}"' in run
  assert '--regex "$cases" --exclude-regex "$skip"' in run
  assert '-R "$cases" -E "$skip"' in run


def test_weekly_sweep_inventories_its_own_selection_for_every_suite():
  root = Path(__file__).resolve().parents[1]
  sweeps = (root / ".github/workflows/scheduled-sweeps.yml").read_text()
  job = _job_body(sweeps, "long-seed-properties")
  inventory = job.split("- name: Require every property suite", 1)[1]
  inventory = inventory.split("\n      - name:", 1)[0]
  sweep = job.split("- name: Run long-seed sweeps", 1)[1]
  probed = re.findall(r"(tess_(?:\w+_)?property_test):", job)

  assert len(probed) == 4
  assert '--label-regex "$PROPERTY_SUITES"' in inventory
  assert sorted(re.findall(r"--require-label (\S+)", inventory)) == sorted(
    probed
  )
  assert '-L "$PROPERTY_SUITES"' in sweep


def _step_script(workflow: str, job: str, step: str) -> str:
  """A step's inline run block, or the tools/ci_* script it runs."""
  body = _job_body(workflow, job)
  block = body.split(f"      - name: {step}\n", 1)[1]
  block = block.split("\n      - ", 1)[0]
  script = _STEP_SCRIPT.search(block)
  if script is not None:
    root = Path(__file__).resolve().parents[1]
    return (root / script.group(1)).read_text()
  block = block.split("        run: |\n", 1)[1]
  lines = []
  for line in block.splitlines():
    if line and not line.startswith("          "):
      break
    lines.append(line.removeprefix("          "))
  return "\n".join(lines) + "\n"


def _git(*args, cwd):
  subprocess.run(
    ("git", "-c", "user.name=t", "-c", "user.email=t.example.invalid",
     *args),
    cwd=cwd, check=True, capture_output=True, text=True,
  )


# Stands in for tools/publish_benchmark_data.py: like the real tool, every
# publication rewrites the top of index.json, so two concurrent
# publications always conflict textually.
_PUBLISH_STUB = '''
import argparse, json, pathlib
parser = argparse.ArgumentParser()
parser.add_argument("--out-dir")
parser.add_argument("--commit")
parser.add_argument("--timestamp")
parser.add_argument("--run-id")
parser.add_argument("baselines", nargs="*")
args = parser.parse_args()
index = pathlib.Path(args.out_dir) / "index.json"
runs = json.loads(index.read_text())["runs"] if index.exists() else []
if args.commit not in runs:
  runs.insert(0, args.commit)
index.write_text(json.dumps({"latest": runs[0], "runs": runs}, indent=1))
'''


def test_benchmark_history_retry_survives_a_concurrent_publication(
  tmp_path,
):
  if shutil.which("git") is None or shutil.which("bash") is None:
    pytest.skip("git and bash are required")
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  script = _step_script(
    workflow, "publish-benchmark-history", "Publish to the data branch"
  )

  remote = tmp_path / "remote.git"
  _git("init", "--bare", "--quiet", str(remote), cwd=tmp_path)
  seed = tmp_path / "seed"
  _git("init", "--quiet", "-b", "benchmark-data", str(seed), cwd=tmp_path)
  (seed / "index.json").write_text(
    json.dumps({"latest": "c0", "runs": ["c0"]}, indent=1)
  )
  _git("add", "-A", cwd=seed)
  _git("commit", "--quiet", "-m", "seed", cwd=seed)
  _git("push", "--quiet", str(remote), "benchmark-data", cwd=seed)

  work = tmp_path / "work"
  (work / "tools").mkdir(parents=True)
  (work / "tools" / "publish_benchmark_data.py").write_text(_PUBLISH_STUB)
  (work / "baselines").mkdir()
  (work / "baselines" / "b.json").write_text("{}")
  _git("init", "--quiet", "-b", "main", str(work), cwd=tmp_path)
  _git("add", "-A", cwd=work)
  _git("commit", "--quiet", "-m", "main", cwd=work)
  _git("remote", "add", "origin", str(remote), cwd=work)

  # The first push is preceded by another run's publication, exactly the
  # race the retry exists for.
  real_git = shutil.which("git")
  wrapper = tmp_path / "bin" / "git"
  wrapper.parent.mkdir()
  competitor = tmp_path / "competitor"
  wrapper.write_text(f"""#!/bin/sh
case " $* " in
  *" push "*)
    if [ ! -e "{tmp_path}/raced" ]; then
      : > "{tmp_path}/raced"
      "{real_git}" clone --quiet -b benchmark-data "{remote}" \\
        "{competitor}" >/dev/null 2>&1
      (cd "{competitor}" &&
        python3 "{work}/tools/publish_benchmark_data.py" --out-dir . \\
          --commit c-other &&
        "{real_git}" -c user.name=o -c user.email=o.example.invalid \\
          commit --quiet -am other &&
        "{real_git}" push --quiet origin benchmark-data) >/dev/null 2>&1
    fi
    ;;
esac
exec "{real_git}" "$@"
""")
  wrapper.chmod(0o755)

  result = subprocess.run(
    ("bash", "-c", script),
    cwd=work,
    capture_output=True,
    text=True,
    env={
      **os.environ,
      "PATH": f"{wrapper.parent}:{os.environ['PATH']}",
      "GIT_CONFIG_GLOBAL": os.devnull,
      "GIT_CONFIG_NOSYSTEM": "1",
      "DATA_BRANCH": "benchmark-data",
      "HEAD_SHA": "c-this-run-0000",
      "RUN_ID": "7",
      "GITHUB_TOKEN": "not-a-token",
    },
    check=False,
  )

  assert (tmp_path / "raced").exists()
  assert result.returncode == 0, result.stdout + result.stderr
  assert "push rejected (attempt 1)" in result.stdout
  published = subprocess.run(
    (real_git, "--git-dir", str(remote), "show", "benchmark-data:index.json"),
    capture_output=True, text=True, check=True,
  ).stdout
  assert json.loads(published)["runs"] == ["c-this-run-0000", "c-other", "c0"]
  # The credential never reached the shared repository configuration.
  config = (work / ".git" / "config").read_text()
  assert "extraheader" not in config


def test_benchmark_history_stops_when_the_branch_cannot_be_queried(
  tmp_path,
):
  # ls-remote exits 2 only for a missing ref; a transport or auth failure
  # must not be mistaken for a first publication and start an orphan.
  if shutil.which("git") is None or shutil.which("bash") is None:
    pytest.skip("git and bash are required")
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  script = _step_script(
    workflow, "publish-benchmark-history", "Publish to the data branch"
  )
  work = tmp_path / "work"
  (work / "tools").mkdir(parents=True)
  (work / "tools" / "publish_benchmark_data.py").write_text(_PUBLISH_STUB)
  _git("init", "--quiet", "-b", "main", str(work), cwd=tmp_path)
  _git("commit", "--quiet", "--allow-empty", "-m", "main", cwd=work)
  _git("remote", "add", "origin", str(tmp_path / "missing.git"), cwd=work)

  result = subprocess.run(
    ("bash", "-c", script), cwd=work, capture_output=True, text=True,
    env={
      **os.environ, "GIT_CONFIG_GLOBAL": os.devnull,
      "GIT_CONFIG_NOSYSTEM": "1", "DATA_BRANCH": "benchmark-data",
      "HEAD_SHA": "c-this-run-0000", "RUN_ID": "7",
      "GITHUB_TOKEN": "not-a-token",
    },
    check=False,
  )

  assert result.returncode == 1, result.stdout + result.stderr
  assert "error: could not query benchmark-data" in result.stderr
  assert "push rejected" not in result.stdout


def test_pages_tag_pushes_skip_this_workflow_and_its_writer_is_gated():
  # What the current workflow controls. Older workflows reachable through a
  # new tag, and direct pushes to gh-pages, need repository rules instead.
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/pages.yml").read_text()
  trigger = workflow.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
  push = trigger.split("  push:\n", 1)[1].split("\n  pull_request:", 1)[0]
  assert push.strip() == "branches: [main]"

  publish = _job_body(workflow, "publish")
  assert "contents: write" in publish
  assert re.search(r"^    environment: github-pages$", publish, re.M)
  assert "git config --local" not in publish
  assert "authorized_git fetch" in publish
  assert "authorized_git -C build/pages push" in publish


def test_pages_build_and_writer_use_one_resolved_source_commit():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/pages.yml").read_text()
  select = _job_body(workflow, "select")

  assert "source_ref: ${{ steps.resolve.outputs.source_ref }}" in select
  assert "steps.pick.outputs.source_ref }}\n" not in select.split(
    "    steps:", 1
  )[0]
  resolve = select.split("- name: Resolve the selected source", 1)[1]
  assert 'gh api "repos/$GITHUB_REPOSITORY/commits/$SOURCE_REF"' in resolve
  assert "^[0-9a-f]{40}$" in resolve
  for job in ("build", "publish"):
    assert (
      "ref: ${{ needs.select.outputs.source_ref || github.sha }}"
      in _job_body(workflow, job)
    )


# Answers the reporter's gh calls from a scenario file. Each endpoint gets
# the output gh would print after applying the step's own --jq filter.
_GH_STUB = r'''#!/usr/bin/env python3
import json, os, sys
args = sys.argv[1:]
scenario = json.load(open(os.environ["GH_SCENARIO"]))
log = open(os.environ["GH_LOG"], "a")
log.write(" ".join(args) + "\n")
joined = " ".join(args)
if args[:2] == ["label", "create"]:
  pass
elif args[:2] == ["issue", "list"]:
  print("[]")
elif args[:2] == ["issue", "create"]:
  print("https://example.invalid/issues/7")
elif args[:2] == ["issue", "comment"]:
  log.write("COMMENTED\n")
elif "/workflows/ci.yml/runs" in joined:
  print(json.dumps({"workflow_runs": scenario["runs"]}))
elif "/jobs?per_page=100" in joined:
  print("\n".join(str(i) for i in scenario["annotations"]))
elif "/check-runs/" in joined:
  job = joined.split("/check-runs/", 1)[1].split("/", 1)[0]
  print("\n".join(scenario["annotations"][job]))
else:
  sys.exit(f"unexpected gh call: {joined}")
'''


def _run_reporter(tmp_path, results, runs, annotations):
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  script = _step_script(
    workflow, "report-failure", "File or update the ci-failure issue"
  )
  bin_dir = tmp_path / "bin"
  bin_dir.mkdir()
  gh = bin_dir / "gh"
  gh.write_text(_GH_STUB)
  gh.chmod(0o755)
  scenario = tmp_path / "scenario.json"
  scenario.write_text(json.dumps({"runs": runs, "annotations": annotations}))
  log = tmp_path / "gh.log"
  log.touch()
  runner_temp = tmp_path / "tmp"
  runner_temp.mkdir()
  result = subprocess.run(
    ("bash", "-e", "-c", script),
    capture_output=True, text=True, check=False,
    env={
      **os.environ,
      "PATH": f"{bin_dir}:{os.environ['PATH']}",
      "GH_SCENARIO": str(scenario), "GH_LOG": str(log),
      "JOB_RESULTS": json.dumps(results),
      "SOURCE_RUN_ATTEMPT": "1", "SOURCE_RUN_ID": "500",
      "SOURCE_RUN_URL": "https://example.invalid/runs/500",
      "GITHUB_EVENT_NAME": "push", "GITHUB_REF_NAME": "main",
      "GITHUB_REPOSITORY": "o/r", "GITHUB_RUN_ID": "500",
      "GITHUB_RUN_ATTEMPT": "1", "GITHUB_RUN_NUMBER": "41",
      "GITHUB_SERVER_URL": "https://example.invalid",
      "RUNNER_TEMP": str(runner_temp),
    },
  )
  return result, "COMMENTED" in log.read_text()


def test_reporter_may_read_the_cancellation_annotations():
  root = Path(__file__).resolve().parents[1]
  reporter = _job_body(
    (root / ".github/workflows/ci.yml").read_text(), "report-failure"
  )
  assert "      checks: read\n" in reporter.split("    steps:", 1)[0]
  assert "/check-runs/$id/annotations" in reporter


_TIMED_OUT = {"gcc-release": {"result": "cancelled"},
              "ci-gate": {"result": "success"}}
_NEWER_QUEUED = [{"event": "push", "head_branch": "main", "run_number": 42}]


@pytest.mark.parametrize(
  ("runs", "note", "reported"),
  [
    # A newer push queued behind a run whose own job hit its ceiling.
    (_NEWER_QUEUED, "The job has exceeded the maximum execution time of 45m0s",
     True),
    ([], "The job has exceeded the maximum execution time of 45m0s", True),
    # Cancelled by that newer run through the workflow's concurrency group.
    (_NEWER_QUEUED, "Canceling since a higher priority waiting request for "
     "ci-push-refs/heads/main exists", False),
  ],
)
def test_reporter_suppresses_only_runs_cancelled_by_a_newer_run(
  tmp_path, runs, note, reported,
):
  if shutil.which("jq") is None or shutil.which("bash") is None:
    pytest.skip("jq and bash are required")
  result, commented = _run_reporter(
    tmp_path, _TIMED_OUT, runs, {"9001": [note, "The operation was canceled."]}
  )

  assert result.returncode == 0, result.stdout + result.stderr
  assert commented is reported, result.stdout


def _needs(job_body: str) -> set[str]:
  block = re.match(r"(?:      - [a-z0-9-]+\n)+",
                   job_body.split("    needs:\n", 1)[1]).group(0)
  return set(re.findall(r"^      - ([a-z0-9-]+)$", block, re.M))


def test_long_steps_of_non_gate_jobs_time_out_before_their_job():
  # A step timeout fails the step, so a hang in a job outside ci-gate
  # arrives at the reporter as a failure rather than as a cancellation.
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  outside = _needs(_job_body(workflow, "report-failure")) - _needs(
    _job_body(workflow, "ci-gate")
  ) - {"ci-gate"}
  long_work = re.compile(
    r"cmake --build|ctest |conan\" create|vcpkg install|_fuzzer |"
    r"check_compatibility_snapshots|mkdocs|publish_benchmark_data|"
    r"detect_change_points"
  )
  checked = 0
  for job in sorted(outside):
    body = _job_body(workflow, job)
    ceiling = re.search(r"^    timeout-minutes: (\d+)$", body, re.M)
    if ceiling is None:
      continue  # a called workflow; its steps are checked in that file
    for step in body.split("\n      - name: ")[1:]:
      if not long_work.search(_with_step_scripts(step)):
        continue
      limit = re.match(r"[^\n]*\n        timeout-minutes: (\d+)\n", step)
      assert limit, f"{job}: {step.splitlines()[0]} has no step timeout"
      assert int(limit.group(1)) <= int(ceiling.group(1)) - 5, (job, step)
      checked += 1
  assert checked >= 14


def test_advisory_gcc_release_reads_only_repository_contents():
  root = Path(__file__).resolve().parents[1]
  workflow = (root / ".github/workflows/ci.yml").read_text()
  body = _job_body(workflow, "gcc-release")
  assert "    permissions:\n      contents: read\n    env:" in body
  assert "ccache-gcc-12-release--" in body
