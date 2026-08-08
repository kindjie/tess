- The optimization log is now assembled from per-experiment fragments in
  `docs/planning/optimization-log.d/` rather than edited in place, the same
  mechanism the changelogs use. Concurrent performance branches were
  conflicting on that one file on every rebase — four times in four
  rebases across one PR stack — and it had reached 23,360 of the
  repository's 24,000-token file limit, close enough to block the next
  entry. Entries from 2026-07-31 and earlier moved verbatim to
  `optimization-log-archive-2026-08-08.md`, leaving both files with room
  to grow. Two headings that had carried their date only in a `- Date:`
  body line were normalized to the `## YYYY-MM-DD - Title` form the
  fragment validator now requires.
