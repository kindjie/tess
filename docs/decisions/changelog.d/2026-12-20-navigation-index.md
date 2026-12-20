## 2026-12-20 - Grow navigation indexes with the search

Ordered trees allocated on every discovery and again during reverse export.
Grid keys can be sparse and domain-qualified, so a direct array over the key
range would require a new domain contract. The experimental query now stores
entries in discovery order and indexes them by linear probing. Snapshot
attachments use contiguous rows in input order. No new dependency is needed.

For non-adversarial keys, the expected lookup cost falls from logarithmic
to constant. The worst case becomes linear in occupied entries. Keeping
indexes at most half full limits typical collisions. Reserving for the full
node limit penalized small graphs. Using the snapshot size instead still
penalized short searches on large graphs and grids. Start every query
with at most 32 labels and double the reservation up to the limit. This
avoids adding a size callback to the domain interface. Insertion takes
expected amortized constant work, but one item can rebuild the label index.

Reserve reverse guidance only at the transition to export. The final
empty pop takes linear work and keeps the retained index proportional to
the reached labels even when most of the snapshot is unreachable.

The frontier keeps its cost and location tie break. Candidate order, work
item counts and exactness are unchanged. Consumers relying on sorted
iteration of the experimental guidance field must now sort explicitly.
Use `guidance_at` for point queries.
