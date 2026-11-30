# tess_world_archive_fuzzer

- `tess_world_archive_fuzzer`: opt-in Clang libFuzzer harness for both archive
  inspection and a typed load into a fixed one-tile schema. Inputs and decoded
  textual seeds are capped at 1 MiB. The corpus holds a current-format
  canonical seed (`canonical-v2.hex`, the persistence golden bytes), the
  format-1 seed it replaced (`legacy-format1.hex`), and truncated and
  bad-magic cases. The harness runs under ASan and UBSan with UBSan
  recovery disabled, so any undefined-behavior report fails the campaign.
  Each input exercises both the raw checksum path and an envelope-normalized
  copy whose repaired length and checksum let mutations reach descriptor,
  chunk, and scalar parsing.
