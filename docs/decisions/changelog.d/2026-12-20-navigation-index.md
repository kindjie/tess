## 2026-12-20 - Size navigation indexes to the snapshot and result

Ordered trees allocated on every discovery and again during reverse export.
Grid keys can be sparse and domain-qualified, so a direct array over the key
range would require a new domain contract. The experimental query now stores
entries in discovery order and indexes them by linear probing. Snapshot
attachments use contiguous rows in input order. No new dependency is needed.

For non-adversarial keys, the expected lookup cost falls from logarithmic
to constant. The worst case becomes linear in occupied entries. Keeping
indexes at most half full limits typical collisions. Initializing every
query for the full node limit penalized small graphs. Use the combined
graph and grid size when known, capped by the limit. For unknown sizes,
double the reservation up to that limit. Insertion then takes expected
amortized constant work, but one item can rebuild the whole label index.

Reserve reverse guidance only at the transition to export. The final
empty pop takes linear work and keeps the retained index proportional to
the reached labels even when most of the snapshot is unreachable.

The frontier keeps its cost and location tie break. Candidate order, work
item counts and exactness are unchanged. Consumers relying on sorted
iteration of the experimental guidance field must now sort explicitly.
Use `guidance_at` for point queries.
