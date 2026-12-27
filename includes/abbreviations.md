*[simulation tick]: One fixed traversal of the sealed simulation schedule.
*[render frame]: One real-time caller update, which may grant zero or more simulation ticks.
*[operation batch]: A collection of operations submitted together for planning and execution.
*[delta frame]: One published set of presentation changes, which may combine multiple simulation ticks.
*[content version]: A practically monotonic value that changes when authoritative chunk content changes.
*[topology version]: A practically monotonic value that changes when topology-relevant state changes.
*[residency generation]: The identity of one interval during which a sparse chunk remains resident.
*[movement class]: A compile-time definition of passability, entry cost, and allowed steps.
*[distance field]: Retained shortest-distance data built from one or more goals for repeated path reads.
*[flow field steering]: On-demand local steps selected from retained distance labels; Tess derives directions at read time instead of retaining a conventional flow field.
*[flow field]: Per-tile movement directions derived from distance-to-goal data for repeated local steering; designed, not currently shipped.
*[lifecycle flow accounting]: Admission, terminal-outcome, outstanding-inventory, residence, and bounded-work accounting for one work lifecycle; distinct from a pathfinding flow field.
*[route cache]: Capacity-bounded retained storage for reusable route results.
*[settle]: A movement-tier run until arrival, the configured no-progress window, or the tick cap, classified after termination.
*[terminal classification]: The five-way per-agent outcome a settle assigns: arrived, goal-occupied, sealed, wedged, or censored.
*[arming]: Enabling a mechanism or recipe for a run, as the armed arm against the canonical arm.
*[navigation domain]: One independently identified graph or grid representation in a composite navigation snapshot.
*[shared guidance]: Remaining destination costs and selected forward transitions across a navigation composition.
