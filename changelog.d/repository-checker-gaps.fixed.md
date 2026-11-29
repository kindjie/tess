- `tools/check_workload_matrix.py` fails an empty `--registrations`
  listing. When compiled listings are given, a family rule must match a
  compiled name in their union; a source literal alone no longer
  satisfies it. Each listing that registers the thread-scaling sweep
  must itself carry every expected worker count.
- `tools/check_budgeted_artifacts.py` requires 3 probe and 5
  confirmation repetitions per capacity-search point. It recomputes each
  point's majority verdict, both band edges and the flapping count,
  rejects deadline counts above admissions and stable votes below the
  99% deadline criterion, and requires `useful_completions` wherever a
  paced wall rate is published.
- `tools/check_public_docs.py` keys declarations by namespace and by any
  trailing `requires` clause, so a documented function no longer covers
  an undocumented one with the same parameters in another namespace or
  under another constraint. A fragment header inherits the namespace
  and non-public scope it is included into, transitively. Inline
  namespaces and a header included from more than one namespace fail as
  unsupported constructs.
- `tools/assemble_changelog.py --release` validates and renders every
  output from one snapshot of the fragments, installs each output with an
  atomic replace, and only then removes fragments whose bytes still equal
  the snapshot. A fragment added or edited during the run is left in
  place and reported. If an install fails after another has succeeded,
  the command exits non-zero and names the files to restore with git
  before rerunning.
- The repository hygiene scan also rejects private-network IPv4
  addresses (10/8 only with a port, a prefix length or a URL position),
  `.lan`, `.home.arpa` and `.ts.net` hostnames, `.local` hosts in URLs,
  several further token families, macOS temporary-folder paths, and
  file URIs that carry a path. IPv6 literals are not covered.
- Benchmark trend charts break lines at missing readings, at runner
  fingerprint changes, and at every run without a usable fingerprint.
  `tools/benchmark_baseline_summary.py` names each row's metric and the
  policy behind its suggested ceiling, accepts `--thresholds-dir`,
  `--metric` and `--floor-ns`, and rejects a negative or non-finite
  `--headroom` or `--floor-ns`.
- An empty sentinel file's error message now names the file.
