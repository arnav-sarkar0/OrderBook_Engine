# Design Decisions

This document covers the reasoning behind choices that aren't obvious from
reading the code alone: why FIFO instead of pro-rata matching, what the
real trade-offs are between the two order book implementations, where the
actual bottlenecks in this system are, and what I'd do differently with
more time. See the [README](../README.md) for what was built and measured;
this is about *why*.

## Matching policy: FIFO vs. pro-rata

This engine uses **strict price-time priority (FIFO)**: at a given price
level, the order that arrived first is filled first, in full, before the
next order at that level gets anything.

That's not the only reasonable choice. **Pro-rata** matching instead splits
an incoming order across all resting orders at the best price,
proportional to their size, regardless of arrival order. Some real
markets - notably certain interest-rate futures - use pro-rata specifically
because of the incentives it creates:

- **FIFO rewards speed.** Being first in the queue at a price gets you
  filled first, which incentivizes market makers to react as fast as
  possible and post large size early. This tends to produce deep,
  aggressively-updated books, but also fuels a latency arms race, since
  being a few microseconds slower than a competitor can mean never getting
  filled at a good price.
- **Pro-rata rewards size over speed.** A market maker quoting a large
  size gets a proportional share of every trade at that price regardless
  of exactly when they posted it, which reduces the incentive to be the
  fastest possible participant and instead rewards being willing to commit
  more capital. This tends to attract a different kind of liquidity
  provider and can produce a different (often better for large size)
  execution experience for large incoming orders.

I chose FIFO here because it's the more common default, simpler to reason
about and test (fill order is deterministic given arrival order alone,
independent of every other resting order's size), and is what most
retail-facing equity venues use. Adding pro-rata as a per-instrument
option would mean changing `PriceLevel::addOrder`'s FIFO list into
something that can also report proportional fills across all orders at a
level in one matching pass - a real structural change, not a flag, which
is why it's listed as a known gap rather than implemented as an
afterthought.

## Why two order book implementations

`OrderBook` (`std::map<Price, PriceLevel>`) and `FlatOrderBook`
(tick-indexed array of price levels) exist side by side, sharing one
matching engine through `MatchingEngineT<BookT>`, specifically so their
performance difference could be *measured* rather than assumed.

The honest result (see the README's Benchmark Results section) is that
**which one wins depends on the machine**, not just the workload. That's
not a shrug - there's a real mechanism behind it:

- Removing the *best* level in `FlatOrderBook` requires scanning forward
  through the array until the next occupied tick is found. In a dense book
  (price levels close together, few gaps) that scan is short - often O(1)
  in practice. In a sparse book (wide price range, few real levels) that
  scan can walk many empty slots.
- `std::map`'s red-black tree gives a consistent O(log n) for the same
  operation regardless of how sparse the book is, at the cost of pointer
  chasing and worse cache locality than a flat array.

Which effect dominates depends on how the CPU's cache hierarchy and branch
predictor handle each access pattern - which is exactly why the same code,
same order sequence, produced opposite rankings on two different machines.
The lesson generalizes past this project: a data-structure choice that's
"obviously faster" in one environment is a measurement question, not a
default answer, and should be re-verified on the actual target hardware
before being treated as settled.

## Where the actual bottlenecks are

In rough order of how much they cost, based on what was actually measured:

1. **Heap allocation for resting orders** (`PriceLevel`'s `std::list`
   node per order) - the pool allocator's ~6-7% p50 improvement quantifies
   this. Real, but smaller than I initially expected, because glibc's
   allocator already does per-size-class caching - this isn't competing
   against a naive `malloc`.
2. **Cross-thread handoff through the SPSC queue** - median cost is small
   (~500ns vs. a direct call's ~200-400ns), but the tail is large and, based
   on the shape of the latency distribution, most likely dominated by OS
   scheduler preemption rather than the queue's own logic. This wasn't
   confirmed directly (no CPU affinity pinning was added to isolate it),
   so it's a strong hypothesis from the data, not a proven cause.
3. **Self-trade prevention and FOK's feasibility pre-check** add real but
   small cost - comparing benchmark runs before and after adding them
   showed p50/p90 essentially unchanged, with only ~100ns added at
   p99/p99.9. Correctness features here were nearly free, which is a good
   outcome worth being able to point to.
4. **`Price` as a `double`** isn't a measured bottleneck in this project
   (the order flow never hit precision edge cases), but it's a latent
   correctness risk rather than a performance one - floating point
   equality comparisons and using `Price` as a `std::map` key can behave
   unexpectedly at the margins, and a real system should use an integer
   tick representation instead.

## What I'd do next, given more time

- **Pin the queue's producer/consumer threads to dedicated CPU cores**
  (`sched_setaffinity`/`pthread_setaffinity_np` on Linux,
  `SetThreadAffinityMask` on Windows) and re-run the paced benchmark, to
  directly test the OS-scheduler-jitter hypothesis in the previous section
  rather than infer it from the distribution shape alone.
- **Switch `Price` to a fixed-point/integer-tick representation.** This
  is the single change most likely to matter if this project grew toward
  something closer to production use.
- **Add pro-rata as a second matching policy**, selectable per book, both
  because it's a natural extension of the existing `PriceLevel`/matching
  split and because implementing both makes the FIFO-vs-pro-rata
  discussion above something demonstrated in code, not just argued in
  prose.
- **Multi-symbol support** - a thin `Symbol -> OrderBook` layer, which
  would also be a natural place to introduce per-symbol configuration
  (tick size, matching policy, self-trade-prevention policy).
