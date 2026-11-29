- Fixed the archive fuzzer so undefined-behaviour reports fail the campaign
  instead of being logged and recovered, and added a current-format seed plus
  a `tess_world_archive_seed_check` test that fails unless at least one
  checked-in seed loads successfully.
