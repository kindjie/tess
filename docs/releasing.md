# Release process

## Exact-SHA release mode

Dispatch `.github/workflows/ci.yml` with all three inputs:

- `ref`: the branch or tag being evaluated;
- `expected_version`: the complete version, such as `1.0.0-rc.1`; and
- `expected_sha`: the full commit SHA.

Select the same branch or tag as the workflow dispatch target and as `ref`.
Reusable release jobs execute only the commit that defines their workflow and
fail unless it matches `expected_sha`; an input cannot redirect privileged
execution to a different revision.

Supplying none runs the ordinary manual full tier. Supplying only part of the
release tuple fails. Release mode checks out and verifies the requested
identity, bypasses path filtering, and requires the complete platform,
configuration, sanitizer, no-exception, no-RTTI, documentation, package,
fuzzing, compatibility, and toolchain-floor matrix. The final job fails if any
required job failed or was skipped and uploads `release-evidence-<sha>` with
the tested SHA, expected version, expected/pinned tool contract, snapshot
inventory, gate results, and checksummed copies of every successful job log
available before the evidence job.
Those retained logs record the actual current and floor tool versions; the
workflow-run URL is supplemental provenance rather than the only copy.

Release mode also stages the canonical CMake install and creates
`tess-<version>-headers.tar.gz`, `tess-<version>-headers.zip`, and
`SHA256SUMS`. Linux consumers compile the extracted assets directly with the
Clang and GCC floors, and a dependent Windows job downloads the same retained
zip and compiles it directly with MSVC. The release-evidence aggregate requires
both jobs.

After the exact-SHA run passes, download the retained
`portable-headers-<sha>` artifact and verify `SHA256SUMS`. Attach those exact
three files to the GitHub release; never regenerate them after the verified
run. The workflow intentionally retains `contents: read`, so publishing the
release stays a deliberate maintainer action rather than giving tested
repository code a write token.

Bind the signed annotated release tag to the successful exact SHA and push it
before creating a draft GitHub release for that tag. Upload the retained tar,
zip, and `SHA256SUMS` to the draft, verify their names and digests and the
archives' embedded version and source commit, then publish the complete draft
once. After publication, require GitHub to report the release immutable,
confirm that the remote tag still targets the tested commit, and run
`gh release verify` plus `gh release verify-asset` for every retained local
asset. Treat any mismatch as a release incident; never replace a published
immutable tag or asset in place.

## 0.13 and the 1.0 candidate

Publish `v0.13.0` only after all breaking API changes, the stable maintenance
API and external chunk adapter, and the [upgrade guide](upgrade-1.0.md) have
landed. The [execution plan](planning/v0.13-to-v1.0-execution-plan.md) owns the
ordered implementation and evidence gates. After 0.13, complete every required
prototype run or explicit no-run disposition before `v1.0.0-rc.1`. Then:

1. solicit and record one substantial downstream evaluation without naming a
   private consumer;
2. add the immutable `compatibility/1.0.0-rc.1` snapshot after resolving the
   evaluation's source-surface findings;
3. assemble changelog fragments for the candidate; and
4. run release mode against the exact candidate SHA and version.

Before assembling, check that each assembled log will stay under the
24,000-token file limit with its pending fragments added. The optimization
log grows fastest: when it would exceed the limit, first move its oldest
entries into a new dated `docs/planning/optimization-log-archive-*.md`
file (archive maintenance is the one permitted direct edit of an assembled
log) and link it from the live log. Set `version` to the unreleased version
without the `v` prefix and `release_date` to the intended tag date in
`YYYY-MM-DD` form. Preview the assembly before writing the logs.

```sh
python3 tools/assemble_changelog.py \
  --release "$version" --date "$release_date" --dry-run
python3 tools/assemble_changelog.py \
  --release "$version" --date "$release_date"
```

If downstream evaluation finds a required breaking correction to a surface
published by 0.13, publish a new breaking minor release and amend the upgrade
guide before creating the snapshot. Never hide that break in an RC.

An RC release-mode fuzz job runs the archive target for 60 minutes with
ASan/UBSan, satisfying the cumulative final-SHA minimum in one reproducible
campaign. Commit every minimized regression input found by that or a shorter
scheduled campaign.

Tag the candidate only after that exact-SHA run passes. Observe it for at least
seven days, then rerun release mode on the same SHA. Any code change requires a
new RC and restarts the observation window. A documentation-only correction
does not restart the time window, but its new GA commit must still pass release
mode.

Publish the RC documentation at its exact SemVer path, without moving the
stable root, by dispatching `.github/workflows/pages.yml` from `main` with
`publish_tag` set to the exact tag (see "Documentation publication" below;
pushing the tag does not run the current Pages workflow). The selected tag
retains its docs, examples, dependencies, and build scripts, plus the checks
coupled to that content. Current tooling assembles and validates the generated
artifact; later authored-content checks are skipped when the selected source
predates them. Verify the deployed RC homepage, API reference, demos, `noindex`
metadata, selector title, and that `/`, `/latest/`, and `/main/` remain on
their respective stable, compatibility, and development content.

## One-time v1.0.0 observation decision

For v1.0.0 only, the maintainer accepts the unchanged stable library headers
as sufficient continuity with the observed `v1.0.0-rc.1` candidate. The
candidate was published on 2026-08-28 at
`566234100187769fe4d7b083448f5e844a0c1f85`. Comparison with the preparation
base `b70c1e6f0d93d636907f17900ff35c147b9b954c` shows no changes under
`include/`, including optional, experimental, and implementation headers.
Later demo, benchmark, documentation, and tooling changes do not restart this
observation window. Clearing the prerelease metadata for GA is expected.

This is a bounded exception to the code-change rule above, not a general
relaxation for later releases. Recheck the header comparison on the final GA
commit; any library-header change requires reconsidering this decision.
The same-RC-SHA post-observation rerun and the complete exact-GA-SHA release
run remain required. Successful ordinary CI is not a substitute for either.
The [downstream follow-up][ga-downstream]
records the additional live-consumer evidence and its limits.

The post-observation RC run initially failed to download the CMake floor.
Its hosted retry passed completely, so the authorized supplemental evidence
substitution was not needed. The [release record][ga-supplement] preserves
the failure, supplemental check, retry outcome, and final GA evidence.

## 1.0 general availability

For GA, clear `TESS_VERSION_PRERELEASE`, assemble all three fragment streams,
and run the exact GA commit through release mode. Before tagging, verify there
is no open, untriaged correctness, security, performance-gate, or
release-process incident. Preserve the successful evidence artifact with the
release records, then tag `v1.0.0`.

After pushing a release tag, dispatch `.github/workflows/pages.yml` from
`main` with `publish_tag` set to that exact tag, as described in
"Documentation publication" below. Verify the dispatched deployment rather
than treating a successful build as publication.

## Minor and patch releases

A 1.x minor or patch release is cut from `main`. The candidate and
observation steps above were written for 1.0; a later release uses them only
when the maintainer calls for a candidate. Prepare the release in one pull
request:

1. Set `TESS_VERSION`, clear `TESS_VERSION_PRERELEASE`, and set the version
   in `ports/tess/vcpkg.json` and the version the tests pin:
   `tests/tess_smoke.cc`, `tests/test_doc_versions.py`, and the golden
   archive literal in `tests/tess_persistence_test.cc`, which records the
   library version and the checksum that covers it.
2. For a minor release, add the `compatibility/<version>` snapshot with the
   [recorded programs](planning/evidence/v1.0/rc2-snapshot/programs.md) and
   compare its inventory with the previous snapshot. A patch release adds
   none. The new snapshot's consumer should take in the coverage of the
   supplementary consumers under `tests/frozen_consumers/`.
3. Check the token headroom of the three assembled logs, archive old
   sections if needed, then run the preview and assembly commands
   [above](#013-and-the-10-candidate) with the new version and tag date.
   The section is dated with the day of the tag. If the tag is made on a
   later day than the assembly, correct the heading before the release-mode
   run; the tagged tree cannot be changed afterwards.
4. Update the release statements that `tools/check_doc_versions.py` checks
   in the README, the documentation home page, and the packaging guide.
5. When the release carries an exceptional correction, write or extend the
   upgrade guide for that minor line; it is the migration guidance the
   [support policy](support.md#deprecation-and-exceptional-corrections)
   requires.

A change that carries fragments can land on `main` after step 3 has
assembled the logs. Release mode refuses a tree with pending fragments, so
fold them into the section already assembled, in this order:

1. Merge the late pull request into `main` first, then merge `main` into
   the release branch. Do not merge the late branch into the release
   branch ahead of `main`: the release branch then adds and removes the
   fragment files itself, shows no change on those paths, and its squash
   merge leaves the fragment files that `main` gained in place.
2. In `CHANGELOG.md`, delete the `## [<version>] - <date>` heading so its
   body sits under `## [Unreleased]`. Assembly refuses to add a second
   section for a version that has one. The decision and optimization logs
   need no such edit: their sections are dated, and assembly places new
   ones in date order.
3. Reassemble the changelogs with the same version and date, then confirm that
   the section exists once and nothing is pending:

   ```sh
   python3 tools/assemble_changelog.py \
     --release "$version" --date "$release_date"
   python3 tools/assemble_changelog.py --require-released "$version"
   ```

A late change that carries no fragment in any of the three streams needs
none of these steps. One that carries only a decision or optimization
fragment needs all of them: assembly checks the version heading whichever
stream is pending. Release mode must pass on the exact commit that is
tagged, so every merge after a release-mode run costs another run: batch
late changes.

After the merge, run release mode against the exact merged commit, then tag,
publish, and verify as described under "Exact-SHA release mode", and
dispatch the Pages workflow with `publish_tag`.

### Development version between releases

After the tag exists, move `main` to the next development version so a
checkout of `main` does not identify itself as the published release. Set
`TESS_VERSION` to the next minor version and `TESS_VERSION_PRERELEASE` to
`dev`, which makes the version `<major>.<minor>.0-dev`. Update the same
version pins as in step 1, and describe the checkout as the unreleased
development API in the README and on the documentation home page, as
`tools/check_doc_versions.py` requires.

The `dev` label has three effects. The snapshot checker asks for no snapshot
of an unreleased minor version, but it requires the tag of every snapshot
already in the tree, so this change cannot pass before the release tag is
pushed. An install of the checkout rejects versioned `find_package`
requests, as every prerelease does. And the packaging guide on `main` shows
unversioned discovery; the stable site, built from the tag, keeps the
versioned request for the release.

## Documentation publication

The published site is the `gh-pages` branch; the Pages deployment only
serves a tree that a workflow committed there. Writing that branch is the
publication step. The Pages workflow on `main` limits its own writer:

- Pushing a `v*` tag does not run the current workflow. A release publishes
  through a dispatch from `main` with `publish_tag`; the `select` job
  resolves that tag to one commit, and both the build and the writer check
  out that commit. The tag's own documentation configuration and helpers
  (MkDocs settings, Mermaid rendering) run in the build; the publication
  tooling comes from `main`.
- The `publish` job, which holds the workflow's only `contents: write`
  token, runs in the `github-pages` environment. Its deployment-branch rule
  (`main` only when this was written) is checked against the run's ref
  before the job starts. If the environment ever requires reviewers, both
  `publish` and `deploy` wait for approval.
- The token reaches only the storage-branch fetch and push, through the
  environment of those two git processes; it is never written to
  `.git/config`.

The workflow cannot prevent the rest. GitHub runs the workflow file of the
commit an event names, so a new `v*` tag on an older commit whose
`pages.yml` still triggers on tags runs that old workflow, whose writer has
`contents: write` and no environment. A writer can also push `gh-pages`
directly, and a tag moved after review publishes the moved content when
dispatched. Only repository rules close these paths: restrict who may
create, update or delete `v*` tags, and restrict updates of `gh-pages` to
the approved publisher. Protect `benchmark-data` against deletion and
non-fast-forward updates as well.

A stable publication updates the `/<major>.<minor>/` tree. It updates the
canonical root and `/latest/` redirects only if the version is at least as
recent as the newest published stable release. An older patch cannot
replace a newer patch in the same line.

Before tagging, run the publication fixture that verifies the selector
hides the matching RC while its exact tree remains served. After deployment,
check the canonical, social and JSON-LD URLs at the root, the root-only
sitemap and `robots.txt`, selector order and RC preservation. Verify API
links, demos and path-preserving `/latest/` redirects.

The vcpkg overlay remains checkout-based through GA. Publish a central-registry
recipe and its release-archive hash only after the archive exists; neither is a
self-fetching in-tree release gate.

[ga-downstream]: planning/evidence/v1.0/rc1-downstream/README.md#pre-ga-follow-up-2026-09-14
[ga-supplement]: planning/evidence/v1.0/ga-release.md
