#include "MatchingEngine.hpp"
#include "OrderBook.hpp"
#include "FlatOrderBook.hpp"
#include "Order.hpp"
#include "OrderGenerator.hpp"
#include "BenchStats.hpp"
#include "Types.hpp"
#include "Side.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

namespace
{

struct BenchResult
{
    std::string label;
    std::size_t orderCount = 0;
    std::size_t tradeCount = 0;
    std::size_t selfTradePreventions = 0;
    std::size_t fokKills = 0;
    double totalSeconds = 0.0;
    std::vector<double> latenciesNs; // one entry per timed submitOrder() call
};

// Runs `orders` through `engine`, timing only the orders from
// [warmupCount, orders.size()). The warm-up prefix still executes for
// real - it's what gets the allocator's free lists/pool slabs, CPU
// caches, and branch predictor into a realistic steady state - it's just
// excluded from the reported latency stats so cold-start costs don't
// pollute them.
template <typename EngineT>
BenchResult runBenchmark(
    const std::string& label,
    EngineT& engine,
    const std::vector<GeneratedOrder>& orders,
    std::size_t warmupCount)
{
    BenchResult result;
    result.label = label;
    result.orderCount = orders.size() - warmupCount;
    result.latenciesNs.reserve(result.orderCount);

    double totalSeconds = 0.0;

    for (std::size_t i = 0; i < orders.size(); ++i)
    {
        const auto& g = orders[i];
        Order order(g.id, g.price, g.quantity, g.side, g.account, g.type);

        if (i < warmupCount)
        {
            // Not timed - just executed, to warm up allocator/pool/cache
            // state before the measured region begins.
            engine.submitOrder(std::move(order));
            continue;
        }

        const auto callStart = std::chrono::steady_clock::now();
        auto trades = engine.submitOrder(std::move(order));
        const auto callEnd = std::chrono::steady_clock::now();

        totalSeconds +=
            std::chrono::duration<double>(callEnd - callStart).count();
        result.tradeCount += trades.size();
        result.latenciesNs.push_back(
            std::chrono::duration<double, std::nano>(callEnd - callStart).count());
    }

    result.totalSeconds = totalSeconds;
    result.selfTradePreventions = engine.selfTradePreventions();
    result.fokKills = engine.fokKills();

    return result;
}

void printResults(const BenchResult& r)
{
    std::vector<double> sorted = r.latenciesNs;
    std::sort(sorted.begin(), sorted.end());

    double sum = 0.0;
    for (double v : sorted) sum += v;
    const double meanNs = sum / static_cast<double>(sorted.size());

    std::printf("==================================================\n");
    std::printf(" %s\n", r.label.c_str());
    std::printf("==================================================\n");
#ifdef USE_POOL_ALLOCATOR
    std::printf("Allocator                : PoolAllocator (custom)\n");
#else
    std::printf("Allocator                : std::allocator (default)\n");
#endif
    std::printf("Orders submitted (timed) : %zu\n", r.orderCount);
    std::printf("Trades generated         : %zu\n", r.tradeCount);
    std::printf("Self-trade preventions   : %zu\n", r.selfTradePreventions);
    std::printf("FOK orders killed        : %zu\n", r.fokKills);
    std::printf("Total wall time (timed)  : %.4f s\n", r.totalSeconds);
    std::printf("Throughput               : %.0f orders/sec\n",
                static_cast<double>(r.orderCount) / r.totalSeconds);
    std::printf("--------------------------------------------------\n");
    std::printf("Per-call latency (submitOrder):\n");
    std::printf("  mean   : %8.1f ns\n", meanNs);
    std::printf("  p50    : %8.1f ns\n", percentile(sorted, 0.50));
    std::printf("  p90    : %8.1f ns\n", percentile(sorted, 0.90));
    std::printf("  p99    : %8.1f ns\n", percentile(sorted, 0.99));
    std::printf("  p99.9  : %8.1f ns\n", percentile(sorted, 0.999));
    std::printf("  max    : %8.1f ns\n", sorted.back());
    std::printf("--------------------------------------------------\n");
    printLatencyHistogram(sorted);
    std::printf("==================================================\n\n");
}

void printComparison(const BenchResult& a, const BenchResult& b)
{
    auto sortedOf = [](const BenchResult& r) {
        std::vector<double> s = r.latenciesNs;
        std::sort(s.begin(), s.end());
        return s;
    };
    std::vector<double> sa = sortedOf(a);
    std::vector<double> sb = sortedOf(b);

    std::printf("==================================================\n");
    std::printf(" Comparison: %s vs %s\n", a.label.c_str(), b.label.c_str());
    std::printf("==================================================\n");
    std::printf("%-12s %15s %15s\n", "", a.label.c_str(), b.label.c_str());
    std::printf("%-12s %12.0f/s %12.0f/s\n", "Throughput",
                static_cast<double>(a.orderCount) / a.totalSeconds,
                static_cast<double>(b.orderCount) / b.totalSeconds);
    std::printf("%-12s %13.1fns %13.1fns\n", "p50", percentile(sa, 0.50), percentile(sb, 0.50));
    std::printf("%-12s %13.1fns %13.1fns\n", "p90", percentile(sa, 0.90), percentile(sb, 0.90));
    std::printf("%-12s %13.1fns %13.1fns\n", "p99", percentile(sa, 0.99), percentile(sb, 0.99));
    std::printf("%-12s %13.1fns %13.1fns\n", "p99.9", percentile(sa, 0.999), percentile(sb, 0.999));
    std::printf("==================================================\n");
}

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

    // Warm up with ~10% of the run (bounded to a sane range) before timing
    // begins - see runBenchmark()'s comment for why.
    const std::size_t warmupCount =
        std::min<std::size_t>(std::max<std::size_t>(numOrders / 10, 1000), 200000);
    const std::size_t totalToGenerate = numOrders + warmupCount;

    std::printf("Generating %zu orders (%zu warm-up + %zu timed)...\n\n",
                totalToGenerate, warmupCount, numOrders);
    const std::vector<GeneratedOrder> orders = generateOrders(totalToGenerate);

    // --- OrderBook (std::map-based) ---
    OrderBook mapBook;
    MatchingEngine mapEngine(mapBook);
    BenchResult mapResult = runBenchmark("OrderBook (std::map)", mapEngine, orders, warmupCount);
    printResults(mapResult);

    // --- FlatOrderBook (tick-array-based) ---
    FlatOrderBook flatBook;
    FlatMatchingEngine flatEngine(flatBook);
    BenchResult flatResult = runBenchmark("FlatOrderBook (tick array)", flatEngine, orders, warmupCount);
    printResults(flatResult);

    printComparison(mapResult, flatResult);

    return 0;
}
