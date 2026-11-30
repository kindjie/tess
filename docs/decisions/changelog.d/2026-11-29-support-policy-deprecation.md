## 2026-11-29 - Restore the deprecation and exceptional-correction rules

- The support policy shipped with 1.0.0 without the deprecation and
  exceptional-correction rules the 1.0 stabilization design specified. They
  are restored verbatim: a stable API may be deprecated in a 1.x minor
  release, removal waits for the next major version, and deprecation notes
  name the replacement and the earliest major release that may remove it.
  Security fixes, removal of undefined behavior, and corrections to behavior
  that contradicts the documented contract may break compatibility through
  an exceptional change that needs a decision-log entry, migration guidance,
  and the smallest practical break.
- No deprecation mechanism (attribute macro or warning policy) was chosen;
  that remains open.
- The stable `tess::maintenance` aliases are documented as covering the
  members and semantics of the types they name, wherever those types are
  defined. Only the `tess::experimental::maintenance` spelling is outside the
  1.x promise.
