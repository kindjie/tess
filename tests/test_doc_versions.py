"""Tests for development-versus-release documentation checks."""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import check_doc_versions as cdv  # noqa: E402


def write_fixture(root: Path, *, readme_package: str = "0.4") -> None:
  (root / "cmake").mkdir()
  (root / "docs").mkdir()
  (root / "cmake" / "tess-version.cmake").write_text(
    "set(TESS_VERSION 0.4.0)\n", encoding="utf-8"
  )
  (root / "CHANGELOG.md").write_text(
    "## [Unreleased]\n\n## [0.3.0] - 2026-07-17\n",
    encoding="utf-8",
  )
  (root / "README.md").write_text(
    "The latest release is `v0.3.0`. This checkout documents the "
    "unreleased `v0.4.0` development API.\n\n"
    f"find_package(tess {readme_package} CONFIG REQUIRED)\n\n"
    "GIT_TAG v0.3.0\n",
    encoding="utf-8",
  )
  (root / "docs" / "index.md").write_text(
    "This site documents the unreleased `v0.4.0` development API.\n",
    encoding="utf-8",
  )
  (root / "docs" / "packaging.md").write_text(
    "Current checkout: `find_package(tess 0.4 CONFIG REQUIRED)`.\n"
    "Latest release: `GIT_TAG v0.3.0`.\n",
    encoding="utf-8",
  )


def write_release_fixture(root: Path) -> None:
  write_fixture(root)
  (root / "CHANGELOG.md").write_text(
    "## [Unreleased]\n\n## [0.4.0] - 2026-07-20\n",
    encoding="utf-8",
  )
  (root / "README.md").write_text(
    "The latest release is `v0.4.0`. This checkout documents the "
    "`v0.4.0` release.\n\n"
    "find_package(tess 0.4 CONFIG REQUIRED)\n\n"
    "GIT_TAG v0.4.0\n",
    encoding="utf-8",
  )
  (root / "docs" / "index.md").write_text(
    "This site documents the `v0.4.0` release.\n", encoding="utf-8"
  )
  (root / "docs" / "packaging.md").write_text(
    "Release: `find_package(tess 0.4 CONFIG REQUIRED)`.\n"
    "Source: `GIT_TAG v0.4.0`.\n",
    encoding="utf-8",
  )


def write_ga_fixture(root: Path) -> None:
  (root / "cmake").mkdir()
  (root / "docs").mkdir()
  (root / "include").mkdir()
  (root / "cmake" / "tess-version.cmake").write_text(
    "set(TESS_VERSION 1.0.0)\n", encoding="utf-8"
  )
  (root / "CHANGELOG.md").write_text(
    "## [Unreleased]\n\n## [1.0.0] - 2026-09-01\n", encoding="utf-8"
  )
  (root / "README.md").write_text(
    "The latest release is `v1.0.0`. This checkout documents the "
    "`v1.0.0` release.\n\n"
    "find_package(tess 1.0 CONFIG REQUIRED)\n\n"
    "GIT_TAG v1.0.0\n",
    encoding="utf-8",
  )
  (root / "docs" / "index.md").write_text(
    "This site documents the `v1.0.0` release.\n", encoding="utf-8"
  )
  (root / "docs" / "packaging.md").write_text(
    "Release: `find_package(tess 1.0 CONFIG REQUIRED)`.\n"
    "Source: `GIT_TAG v1.0.0`.\n",
    encoding="utf-8",
  )


def test_check_repository_accepts_a_clean_ga_checkout(tmp_path):
  write_ga_fixture(tmp_path)

  assert cdv.check_repository(tmp_path) == []


@pytest.mark.parametrize(
  "relative",
  ["docs/architecture.md", "include/schedule.h", "README.md"],
)
def test_check_repository_rejects_pre_1_0_claims_after_ga(
  tmp_path, relative
):
  write_ga_fixture(tmp_path)
  path = tmp_path / relative
  path.write_text(
    path.read_text(encoding="utf-8") if path.exists() else "",
    encoding="utf-8",
  )
  with path.open("a", encoding="utf-8") as handle:
    handle.write("\nThis is the current pre-1.0 scope.\n")

  assert any(
    failure.startswith(f"{relative}:") and "pre-1.0" in failure
    for failure in cdv.check_repository(tmp_path)
  )


def test_check_repository_allows_pre_1_0_history_after_ga(tmp_path):
  write_ga_fixture(tmp_path)
  (tmp_path / "docs" / "upgrade-1.0.md").write_text(
    "Applications holding pre-1.0 archives must re-export them.\n",
    encoding="utf-8",
  )
  (tmp_path / "docs" / "tdd").mkdir()
  (tmp_path / "docs" / "tdd" / "plan.md").write_text(
    "The pre-1.0 staging plan is recorded here.\n", encoding="utf-8"
  )

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_ignores_pre_1_0_claims_before_ga(tmp_path):
  write_fixture(tmp_path)
  (tmp_path / "docs" / "architecture.md").write_text(
    "This is the current pre-1.0 scope.\n", encoding="utf-8"
  )

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_accepts_separate_development_and_release_versions(
  tmp_path,
):
  write_fixture(tmp_path)

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_rejects_release_constraint_for_current_checkout(
  tmp_path,
):
  write_fixture(tmp_path, readme_package="0.3")

  assert cdv.check_repository(tmp_path) == [
    "README.md: current-checkout find_package must request 0.4, not 0.3"
  ]


def test_check_repository_rejects_stale_later_find_package(tmp_path):
  write_fixture(tmp_path)
  readme = tmp_path / "README.md"
  readme.write_text(
    readme.read_text(encoding="utf-8")
    + "\nfind_package(tess 0.3 CONFIG REQUIRED)\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "README.md: current-checkout find_package must request 0.4, not 0.3"
  ]


def test_check_repository_rejects_stale_packaging_find_package(tmp_path):
  write_fixture(tmp_path)
  packaging = tmp_path / "docs" / "packaging.md"
  packaging.write_text(
    packaging.read_text(encoding="utf-8")
    + "\nfind_package(tess 0.3 CONFIG REQUIRED)\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "docs/packaging.md: current-checkout find_package must request "
    "0.4, not 0.3"
  ]


def test_check_repository_rejects_patch_version_requirement(tmp_path):
  write_fixture(tmp_path, readme_package="0.4.1")

  assert cdv.check_repository(tmp_path) == [
    "README.md: current-checkout find_package must request 0.4, not 0.4.1"
  ]


def test_check_repository_rejects_packaging_without_find_package(tmp_path):
  write_fixture(tmp_path)
  packaging = tmp_path / "docs" / "packaging.md"
  packaging.write_text(
    "\n".join(
      line
      for line in packaging.read_text(encoding="utf-8").splitlines()
      if "find_package" not in line
    )
    + "\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "docs/packaging.md: current-checkout find_package must request 0.4"
  ]


def test_check_repository_accepts_readme_without_find_package(tmp_path):
  write_fixture(tmp_path)
  readme = tmp_path / "README.md"
  readme.write_text(
    "\n".join(
      line
      for line in readme.read_text(encoding="utf-8").splitlines()
      if "find_package" not in line
    )
    + "\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_accepts_readme_without_fetch_tag(tmp_path):
  write_fixture(tmp_path)
  readme = tmp_path / "README.md"
  readme.write_text(
    "\n".join(
      line
      for line in readme.read_text(encoding="utf-8").splitlines()
      if "GIT_TAG" not in line
    )
    + "\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_rejects_stale_readme_fetch_tag(tmp_path):
  write_fixture(tmp_path)
  readme = tmp_path / "README.md"
  readme.write_text(
    readme.read_text(encoding="utf-8").replace(
      "GIT_TAG v0.3.0", "GIT_TAG v0.2.0"
    ),
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "README.md: release FetchContent tag must be v0.3.0; found v0.2.0"
  ]


@pytest.mark.parametrize("invalid_tag", ["main", "v0.2", "v0.3.0-rc1"])
def test_check_repository_rejects_malformed_readme_fetch_tag(
  tmp_path, invalid_tag
):
  write_fixture(tmp_path)
  readme = tmp_path / "README.md"
  readme.write_text(
    readme.read_text(encoding="utf-8").replace(
      "GIT_TAG v0.3.0", f"GIT_TAG {invalid_tag}"
    ),
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "README.md: release FetchContent tag must be v0.3.0; "
    f"found {invalid_tag}"
  ]


def test_check_repository_rejects_packaging_without_fetch_tag(tmp_path):
  write_fixture(tmp_path)
  packaging = tmp_path / "docs" / "packaging.md"
  packaging.write_text(
    "\n".join(
      line
      for line in packaging.read_text(encoding="utf-8").splitlines()
      if "GIT_TAG" not in line
    )
    + "\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "docs/packaging.md: release FetchContent tag must be v0.3.0; found none"
  ]


def test_check_repository_accepts_release_checkout(tmp_path):
  write_release_fixture(tmp_path)

  assert cdv.check_repository(tmp_path) == []


def test_check_repository_rejects_unreleased_claim_in_release_checkout(
  tmp_path,
):
  write_release_fixture(tmp_path)
  index = tmp_path / "docs" / "index.md"
  index.write_text(
    "This site documents the unreleased `v0.4.0` development API.\n",
    encoding="utf-8",
  )

  assert cdv.check_repository(tmp_path) == [
    "docs/index.md: release checkout still describes v0.4.0 as unreleased"
  ]


def test_check_repository_rejects_source_older_than_release(tmp_path):
  write_release_fixture(tmp_path)
  (tmp_path / "cmake" / "tess-version.cmake").write_text(
    "set(TESS_VERSION 0.3.0)\n", encoding="utf-8"
  )

  assert (
    "cmake/tess-version.cmake: source version must not be older than "
    "latest release v0.4.0"
  ) in cdv.check_repository(tmp_path)


def test_repository_targets_v120_release():
  source = (cdv.REPO_ROOT / "cmake" / "tess-version.cmake").read_text(
    encoding="utf-8"
  )

  assert "set(TESS_VERSION 1.2.0)" in source
  assert 'set(TESS_VERSION_PRERELEASE "")' in source
  assert cdv.check_repository() == []
