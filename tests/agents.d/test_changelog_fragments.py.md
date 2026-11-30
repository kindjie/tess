# test_changelog_fragments.py

- `test_changelog_fragments.py`: verifies changelog fragment naming and
  shape, category grouping, newest-first decision ordering, and that
  assembly consumes fragments, preserves prior releases, and writes
  nothing at all when any fragment is invalid. Assembly consumes only the
  rendered snapshot: a fragment added mid-run stays pending and is
  reported, one edited mid-run (line endings included) is kept and fails
  the run, a failure installing the second output names the first and
  removes no fragment, and no temporary or state file is left behind.
