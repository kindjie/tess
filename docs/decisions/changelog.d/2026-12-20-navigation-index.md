## 2026-12-20 - Reserve dense navigation indexes at initialization

Ordered trees allocated on every discovery and again during reverse export.
Grid keys can be sparse and domain-qualified, so a direct array over the key
range would require a new domain contract. The experimental query now stores
entries in discovery order and indexes them by linear probing. Snapshot
attachments use contiguous rows in input order. No new dependency is needed.

For non-adversarial keys, the expected lookup cost falls from logarithmic
to constant. The worst case becomes linear in occupied entries. Reserving
at most half-full indexes limits typical collisions and avoids rehashing
during a work item. Initializing the slots costs linear work in the node
limit once per query. Reusing an internal map advances a generation on clear
and resets all slots only on wrap. Fresh queries still pay the initial cost.

The frontier keeps its cost and location tie break. Candidate order, work
item counts and exactness are unchanged. Consumers relying on sorted
iteration of the experimental guidance field must now sort explicitly.
Use `guidance_at` for point queries.
