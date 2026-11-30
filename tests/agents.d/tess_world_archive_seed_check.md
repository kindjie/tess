# tess_world_archive_seed_check

- `tess_world_archive_seed_check`: fails unless at least one checked-in
  archive fuzz seed both inspects and loads successfully through the
  fuzzer's own schema and textual-seed decoder
  (`tests/fuzz/world_archive_fuzz_input.h`). It runs in every test build and,
  in the fuzzing build, before the campaign under ASan and UBSan, so a
  corpus left behind by an archive format change fails instead of starting
  every campaign from rejected inputs.
