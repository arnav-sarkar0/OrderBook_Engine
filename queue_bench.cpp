#include "MatchingEngine.hpp"
#include "OrderBook.hpp"
#include "Order.hpp"
#include "OrderGenerator.hpp"
#include "SpscRingBuffer.hpp"
#include "BenchStats.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <thread>
#include <vector>

namespace
{

struct QueueItem
{
    Order order;
    std::chrono::steady_clock::time_point enqueuedAt;
};

// 65536 slots (65535 usable - see SpscRingBuffer's capacity() comment).
// Large enough that the producer essentially never has to spin waiting
// for the consumer to catch up in this benchmark, since the consumer is
// faster per-item than the producer's push+timestamp overhead.
constexpr std::size_t kQueueCapacity = 1 << 16;

} // namespace

int main(int argc, char** argv)
{
    std::size_t numOrders = 1'000'000;
    if (argc > 1)
    {
        numOrders = static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10));
        if (numOrders == 0)
        {
            std::fprintf(stderr, "Order count must be > 0\n");
            return 1;
        }
    }

    // Optional 2nd argument: target arrival rate in orders/sec. 0 (the
    // default) means "unthrottled" - the producer pushes as fast as it
    // can, which is a deliberate stress/saturation test, NOT a measurement
    // of real end-to-end latency. If order arrivals genuinely outpace the
    // consumer's drain rate, the queue fills and stays full, and the
    // "latency" you'd measure is dominated by time spent waiting in a
    // backlog, not by the queue/matching engine's actual per-order cost.
    // Pass a realistic target rate (comfortably below the consumer's max
    // throughput, which orderbook_bench will tell you) to measure genuine
    // steady-state latency instead, e.g.:
    //   ./orderbook_queue_bench 1000000 500000
    double targetRate = 0.0;
    if (argc > 2)
    {
        targetRate = std::strtod(argv[2], nullptr);
        if (targetRate < 0.0)
        {
            std::fprintf(stderr, "Target rate must be >= 0\n");
            return 1;
        }
    }

    const std::size_t warmupCount =
        std::min<std::size_t>(std::max<std::size_t>(numOrders / 10, 1000), 200000);
    const std::size_t total = numOrders + warmupCount;

    if (targetRate > 0.0)
    {
        std::printf(
            "Generating %zu orders (%zu warm-up + %zu timed), paced at "
            "~%.0f orders/sec...\n\n",
            total, warmupCount, numOrders, targetRate);
    }
    else
    {
        std::printf(
            "Generating %zu orders (%zu warm-up + %zu timed), UNTHROTTLED "
            "(stress/saturation test - see note above main() for why this "
            "isn't a true latency measurement)...\n\n",
            total, warmupCount, numOrders);
    }

    const std::vector<GeneratedOrder> orders = generateOrders(total);

    static SpscRingBuffer<QueueItem, kQueueCapacity> queue;

    std::atomic<std::size_t> maxObservedDepth{0};

    // --- Producer thread: order entry ---
    // Simulates an upstream order-entry layer handing orders off to the
    // matching engine. Never touches the OrderBook/MatchingEngine directly
    // - the whole point is that the only thing shared between threads is
    // the ring buffer itself.
    std::thread producer([&]() {
        const auto pacingStart = std::chrono::steady_clock::now();
        const std::chrono::duration<double> interval =
            targetRate > 0.0
                ? std::chrono::duration<double>(1.0 / targetRate)
                : std::chrono::duration<double>(0.0);

        for (std::size_t i = 0; i < orders.size(); ++i)
        {
            const auto& g = orders[i];

            if (targetRate > 0.0)
            {
                // Busy-wait (not sleep_until) to hit the target arrival
                // time precisely: at rates of hundreds of thousands of
                // orders/sec, the inter-arrival interval is far shorter
                // than typical OS sleep granularity, so sleeping would
                // just oversleep every time and the pacing would be
                // meaningless. Same CPU-pinning trade-off as the
                // full/empty spins elsewhere in this file.
                const auto targetTime = pacingStart + i * interval;
                while (std::chrono::steady_clock::now() < targetTime)
                {
                    // spin
                }
            }

            Order order(g.id, g.price, g.quantity, g.side, g.account, g.type);
            QueueItem item{std::move(order), std::chrono::steady_clock::now()};

            // Busy-spin rather than yield/sleep on a full queue: in a
            // low-latency system you never want the producer voluntarily
            // giving up its CPU slice and waiting to be rescheduled by the
            // OS - that reintroduces exactly the scheduling jitter this
            // whole architecture exists to avoid. The trade-off is this
            // thread pins a full CPU core the entire time it's running,
            // spinning whenever the queue is momentarily full.
            while (!queue.tryPush(item))
            {
                // spin
            }

            const std::size_t depth = queue.sizeApprox();
            std::size_t prevMax = maxObservedDepth.load(std::memory_order_relaxed);
            while (depth > prevMax &&
                   !maxObservedDepth.compare_exchange_weak(
                       prevMax, depth, std::memory_order_relaxed))
            {
                // retry with the updated prevMax that compare_exchange_weak wrote back
            }
        }
    });

    // --- Consumer thread (this thread): the matching engine ---
    // Owns the OrderBook exclusively - no locks needed on it, since only
    // this thread ever touches it. This is the core of the Disruptor-style
    // design: single-writer state, synchronized with the rest of the
    // system purely through the ring buffer's memory ordering.
    OrderBook book;
    MatchingEngine engine(book);

    std::vector<double> latenciesNs; // enqueue -> fully processed, end-to-end
    latenciesNs.reserve(numOrders);
    std::size_t tradeCount = 0;
    std::size_t processed = 0;

    std::chrono::steady_clock::time_point timedRegionStart{};

    while (processed < total)
    {
        std::optional<QueueItem> popped = queue.tryPop();
        if (!popped.has_value())
        {
            // Busy-spin on an empty queue for the same reason as the
            // producer's busy-spin on a full one - see above.
            continue;
        }

        QueueItem item = std::move(*popped);
        auto trades = engine.submitOrder(std::move(item.order));
        const auto processedAt = std::chrono::steady_clock::now();
        ++processed;

        if (processed == warmupCount)
        {
            timedRegionStart = processedAt;
        }
        if (processed <= warmupCount)
        {
            continue; // still warming up
        }

        tradeCount += trades.size();
        latenciesNs.push_back(
            std::chrono::duration<double, std::nano>(processedAt - item.enqueuedAt).count());
    }

    const auto consumerEnd = std::chrono::steady_clock::now();
    producer.join();

    const double totalSeconds =
        std::chrono::duration<double>(consumerEnd - timedRegionStart).count();

    std::vector<double> sorted = latenciesNs;
    std::sort(sorted.begin(), sorted.end());

    double sum = 0.0;
    for (double v : sorted) sum += v;
    const double meanNs = sum / static_cast<double>(sorted.size());

    std::printf("==================================================\n");
    std::printf(" Queued Pipeline Benchmark (producer thread -> SPSC ring buffer -> consumer/matching thread)\n");
    std::printf("==================================================\n");
#ifdef USE_POOL_ALLOCATOR
    std::printf("Allocator                : PoolAllocator (custom)\n");
#else
    std::printf("Allocator                : std::allocator (default)\n");
#endif
    std::printf("Queue capacity           : %zu (usable: %zu)\n",
                static_cast<std::size_t>(kQueueCapacity),
                decltype(queue)::capacity());
    std::printf("Max observed queue depth : %zu\n", maxObservedDepth.load());
    std::printf("Orders submitted (timed) : %zu\n", numOrders);
    std::printf("Trades generated         : %zu\n", tradeCount);
    std::printf("Total wall time (timed)  : %.4f s\n", totalSeconds);
    std::printf("Throughput               : %.0f orders/sec\n",
                static_cast<double>(numOrders) / totalSeconds);
    std::printf("--------------------------------------------------\n");
    std::printf("End-to-end latency (enqueue -> fully matched):\n");
    std::printf("  mean   : %8.1f ns\n", meanNs);
    std::printf("  p50    : %8.1f ns\n", percentile(sorted, 0.50));
    std::printf("  p90    : %8.1f ns\n", percentile(sorted, 0.90));
    std::printf("  p99    : %8.1f ns\n", percentile(sorted, 0.99));
    std::printf("  p99.9  : %8.1f ns\n", percentile(sorted, 0.999));
    std::printf("  max    : %8.1f ns\n", sorted.empty() ? 0.0 : sorted.back());
    std::printf("--------------------------------------------------\n");
    printLatencyHistogram(sorted);
    std::printf("==================================================\n");

    const std::size_t usableCapacity = decltype(queue)::capacity();
    if (maxObservedDepth.load() >= usableCapacity)
    {
        std::printf(
            "\n*** WARNING: the queue reached full capacity (%zu/%zu) during\n"
            "*** this run. The producer outpaced the consumer, so the\n"
            "*** latency numbers above are dominated by backlog queueing\n"
            "*** delay, NOT the true per-order cost of this architecture.\n"
            "*** Re-run with a target rate as a 2nd argument, comfortably\n"
            "*** below orderbook_bench's measured throughput, e.g.:\n"
            "***   ./orderbook_queue_bench %zu 500000\n\n",
            maxObservedDepth.load(), usableCapacity, numOrders);
    }
    else
    {
        std::printf(
            "Note: compare against orderbook_bench's direct-call OrderBook\n"
            "p50/p90/p99 to see the queueing layer's added latency - this\n"
            "number includes cross-thread handoff cost that a direct\n"
            "function call doesn't pay.\n");
    }

    return 0;
}
