# OrderBookEngine

A single-instrument limit order book and matching engine in modern C++20,
built to explore both **correctness** (price-time priority, order types,
self-trade prevention) and **performance engineering** (allocator design,
data structure trade-offs, lock-free concurrency) in a latency-sensitive
system.

This isn't a toy that only handles the happy path - it supports Limit,
Market, IOC, and FOK orders with correct semantics, prevents self-trading,
has 23 passing unit tests, and ships two interchangeable order book
implementations plus a lock-free producer/consumer pipeline, all benchmarked
against each other with real (not assumed) numbers. See [Design
Decisions](docs/DESIGN.md) for the reasoning behind the choices below, and
[Benchmark Results](#benchmark-results) for what was actually measured
and why some of it surprised me.

## Features

- **Price-time priority matching** - FIFO within each price level.
- **Order types**: Limit (rests in the book), Market (crosses at any
  price), IOC (fills what it can immediately, kills the rest), FOK (fills
  completely right now or not at all, with a pre-check that walks the book
  before committing to anything).
- **Self-trade prevention** - an order never trades against a resting
  order from the same account; the resting order is cancelled and matching
  continues against the next one in the queue.
- **Two order book implementations**, sharing one matching engine via a
  C++ template (`MatchingEngineT<BookT>`):
  - `OrderBook` - price levels in a `std::map`, O(log n) inserts.
  - `FlatOrderBook` - price levels in a tick-indexed flat array, O(1)
    amortized inserts, with documented trade-offs around sparse books.
- **Custom pool allocator** (`PoolAllocator<T>`) for the order list nodes,
  toggleable via a CMake option so it can be A/B benchmarked rather than
  assumed to help.
- **Lock-free SPSC ring buffer** (`SpscRingBuffer<T, Capacity>`) feeding a
  producer/consumer pipeline (`orderbook_queue_bench`) - a small-scale
  version of the LMAX Disruptor pattern: order entry and matching run on
  separate threads with no locks, synchronized purely through atomic
  memory ordering.
- **23 unit tests** covering price-time priority, partial fills, overfill/
  underfill edge cases, level cleanup on cancel, and every order-type/STP
  interaction - `tests/test_main.cpp`, no external test framework
  required.
- Verified with **AddressSanitizer/UndefinedBehaviorSanitizer** (core
  logic) and **ThreadSanitizer** (the SPSC queue) - no issues found.

## Build

Requires CMake 3.16+ and a C++20 compiler (GCC 10+, Clang 12+, or MSVC).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

This produces three executables in `build/`:

| Executable | What it does |
|---|---|
| `orderbook_tests` | Runs the 23-test suite, exits non-zero on failure |
| `orderbook_bench` | Direct-call benchmark: `OrderBook` vs `FlatOrderBook`, with warm-up, latency percentiles, and an ASCII histogram |
| `orderbook_queue_bench` | Producer/consumer benchmark through the lock-free queue |

```bash
./build/orderbook_tests
./build/orderbook_bench 1000000
./build/orderbook_queue_bench 1000000 <target_orders_per_sec>
```

`orderbook_queue_bench`'s second argument paces the producer to a target
rate (recommended: comfortably below whatever `orderbook_bench` reports as
throughput). Omitting it runs unthrottled as a deliberate saturation/stress
test - the tool prints an explicit warning if the queue actually fills, so
the output can't be misread as a real latency number.

A/B testing the pool allocator:
```bash
cmake -S . -B build-pool   -DCMAKE_BUILD_TYPE=Release -DUSE_POOL_ALLOCATOR=ON
cmake -S . -B build-nopool -DCMAKE_BUILD_TYPE=Release -DUSE_POOL_ALLOCATOR=OFF
```

## Benchmark Results

All numbers below are real measured output, not estimates - and in two
places the results didn't match my initial expectation, which I think is
more useful to show than to hide.

### Pool allocator: modest, real improvement

Averaged over 5 alternating runs at 2M orders each:

| | Pooled | Non-pooled |
|---|---|---|
| p50 latency | ~106 ns | ~113 ns |

A consistent **~6-7% improvement at p50**, not a dramatic win. This makes
sense in hindsight: `Order` objects are small and short-lived, and glibc's
allocator already has thread-local caching and per-size-class free lists -
it isn't a naive `malloc`/`free`. The pool wins by skipping allocator
bookkeeping and improving locality, but it's competing against a
reasonably good baseline, not a bad one.

### Map vs. flat array: the winner depends on the machine

| | OrderBook (`std::map`) | FlatOrderBook (array) |
|---|---|---|
| **Sandbox** p50 / p99 | 121ns / 431ns | **102ns** / 462ns |
| **Dev machine** p50 / p99 | **200ns** / **800ns** | 200ns / 1000ns |

Same fixed-seed order sequence, same code, two different machines - and
the winner flips. On the sandbox the array won on the median; on a
different CPU the map won across the board. This is exactly the trade-off
documented in `FlatOrderBook.hpp`: removing the best price level requires
scanning forward through the array for the next occupied tick, which costs
more when the book has gaps between levels, whereas `std::map`'s tree
traversal is a consistent O(log n) regardless of sparsity - and how that
trade-off nets out depends on cache size, allocator behavior, and branch
prediction on the actual hardware. Lesson: **don't trust a data-structure
benchmark from a machine that isn't your target machine.**

### Lock-free queue: near-free median, tail dominated by OS scheduling

Paced at 2M orders/sec (below the ~4M/s direct-call ceiling):

- **p50 ≈ 500ns** - essentially the same as a direct call plus a small,
  honest queue overhead.
- **p90/p99/max reach into the hundreds of microseconds to ~1ms** - a
  long tail.

The median result shows the architecture itself is sound. The tail is very
likely OS scheduler preemption: two threads busy-spinning on a
general-purpose (non-real-time) OS periodically lose their core to other
work, and losing a core for even a fraction of a millisecond shows up
exactly as this kind of tail. Real low-latency systems solve this with CPU
affinity pinning and real-time thread priorities - not yet implemented
here (see [Known Limitations](#known-limitations)).

The very first version of this benchmark reported a misleadingly bad
19ms median latency - the producer was running unthrottled and simply
outpacing the consumer, so the queue stayed full and the "latency" was
backlog drain time, not real system latency. Fixed by adding explicit
pacing and an automatic saturation warning (see `queue_bench.cpp`).

## Known Limitations

Being upfront about these matters more than pretending they don't exist:

- **`Price` is a `double`**, not a fixed-point/integer-tick type. Fine for
  this project, but risky for anything closer to production: floating
  point equality comparisons and `std::map<Price, ...>` keys can behave
  unexpectedly at scale. A real system should represent price as an
  integer number of ticks.
- **Single instrument.** There's no `Symbol -> OrderBook` layer; this
  models one order book, not a venue.
- **Queue tail latency isn't pinned down.** The `orderbook_queue_bench`
  tail is presumed to be OS scheduler jitter based on the shape of the
  distribution, but CPU affinity pinning (to isolate threads onto
  dedicated cores) hasn't been added yet to confirm that directly.
- **FIFO-only matching.** No pro-rata option - see the [design
  doc](docs/DESIGN.md) for why an exchange might choose one over the
  other.

## Project Layout

```
include/            Public headers
  Types.hpp            Price, Quantity, OrderID, AccountID (strong types)
  Order.hpp            Order + OrderStatus/OrderType
  PriceLevel.hpp       FIFO list of orders at one price
  OrderBook.hpp        std::map-based book
  FlatOrderBook.hpp     tick-array-based book
  MatchingEngine.hpp   templated matching engine (works with either book)
  PoolAllocator.hpp    free-list allocator for PriceLevel's order list
  SpscRingBuffer.hpp   lock-free producer/consumer queue
  OrderGenerator.hpp   shared synthetic order-stream generator (benchmarks)
  BenchStats.hpp       shared percentile/histogram helpers (benchmarks)
src/                 Implementations + the three executables' entry points
tests/               Dependency-free test suite
docs/DESIGN.md       Design rationale and trade-off discussion
```
