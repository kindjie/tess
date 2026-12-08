## 2026-12-06 - Unit route cache gains a key-only mode as a staleness value

- A same-goal suffix hit can return a different tile sequence of the same
  cost than a search, so routes from the unit route cache depend on what
  the cache has seen. Suffix hits are served for unit-cost models without
  special transitions, and a consumer of such a model that needs the same
  route on every peer or after a load could only disable the cache.
  `UnitRouteStaleness::WholeWorldExactKeyOnly` keeps exact-key hits and
  gives up suffix hits.
- The opt-out is a third enumerator, not a new
  `PathRuntimeCachePolicy` member. The 1.x contract fixes the public
  data members of existing stable types and allows enumerators to be
  appended, so a member would have had to wait for 2.0. An enumerator
  also reaches every layer that already carries the policy, including the
  path-agent tick configuration, with no new plumbing.
- Folding it into the staleness enumeration costs nothing in expressible
  behaviour. Key-only serving combined with `ScopedFeasible` would not give
  history-independent routes, because a scoped entry can outlive an edit
  that changes what a search returns, so that combination has no guarantee
  a consumer could use. If 2.0 reopens the policy struct, staleness and
  suffix reuse can be separated then.
- Entries stored under the mode are not added to the suffix index, so a
  store does less work. Switching to or from the mode drops every entry,
  as every staleness switch does, which keeps the index consistent with
  the entries it covers.
- A new method on `PathRequestRuntime` was rejected: it would have been a
  second configuration channel, held on the runtime, beside the policy the
  runtime applies on every processing call.
- The default stays `WholeWorldExact`. Changing it would change which
  tiles existing consumers receive.
