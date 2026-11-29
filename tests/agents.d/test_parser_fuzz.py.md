# test_parser_fuzz.py

- `test_parser_fuzz.py`: seeded fuzzing of the tooling parsers
  (redesign section 3.4, phase 7 slice c). Every parser it covers eats
  data the repository does not hand-write — Google Benchmark JSON from
  a run that may have been killed mid-write, a hand-edited sentinel
  file — so malformed input is a normal operating condition, not an
  abuse case.

  The property is NOT "never fails": refusing bad input is the job. It
  is that a parser fails *diagnosably* — a tool error naming the file
  and the problem, rather than an AttributeError from the middle of a
  comprehension, which tells an operator nothing about what to fix.

  Each parser has exactly one accepted refusal, its tool's `ToolError`,
  and the message must name the input (the file path, or "benchmark
  output" for `parse_results`) plus the problem. Every other exception,
  including a raw `KeyError`, `TypeError` or `ValueError`, fails the
  case: each `main` catches only `ToolError`, so those reach the
  operator as a traceback naming no file. Requiring the file name
  surfaced an empty-sentinels refusal that did not name its file.

  It found real defects on its first run: `paired_bench.parse_results`
  caught four exception types but not `AttributeError`, so a payload
  whose top level was not an object (`null`, a bare number, a list —
  i.e. a truncated write) escaped as a raw traceback; and
  `load_config` indexed `data["sentinels"].items()` without a shape
  check. Both now raise `ToolError`. Hand-written edge payloads the
  generator does not reach (a timing too large for a float, duplicated
  rows, errored and skipped rows, a Boolean time) must also be refused
  by name.

  `test_the_fuzzer_can_actually_fail` and
  `test_every_parser_reaches_a_success_path` are load-bearing: the
  first proves the harness fails on raw `IndexError`, `KeyError`,
  `TypeError` and `ValueError`, on the other tool's refusal type, and
  on a refusal that does not name its input (note `pytest.fail` raises
  `Failed`, which derives from BaseException, so catching `Exception`
  silently misses it); the second requires EACH parser both to accept
  and to refuse at least one seed. Its first
  version only checked that `json.loads` succeeded somewhere, which is
  not the same thing: the paired parsers need specific benchmark names
  and parameter keys, so all 200 seeds were rejected while the
  assertion passed — a parser that rejected literally everything would
  have satisfied it. Measured: without a deliberately valid payload
  shape, `parse_results` and `load_config` accept zero seeds.
