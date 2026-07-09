#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

// `sorted` must already be sorted ascending.
inline double percentile(const std::vector<double>& sorted, double p)
{
    if (sorted.empty())
    {
        return 0.0;
    }
    std::size_t idx = static_cast<std::size_t>(p * (sorted.size() - 1));
    return sorted[idx];
}

// A compact ASCII histogram on a log2 scale, since latency distributions
// like this are dominated by a tight cluster near the median with a long
// tail stretching out to a rare, much larger outlier - a linear-scale
// histogram would put ~99% of the mass in the first bucket and be useless.
// `sorted` must already be sorted ascending.
inline void printLatencyHistogram(const std::vector<double>& sorted)
{
    if (sorted.empty())
    {
        return;
    }

    std::vector<double> bounds;
    double b = 50.0;
    const double maxVal = sorted.back();
    while (b < maxVal)
    {
        bounds.push_back(b);
        b *= 2.0;
    }
    bounds.push_back(b); // final bound strictly above every sample

    std::vector<std::size_t> counts(bounds.size(), 0);
    for (double v : sorted)
    {
        auto it = std::upper_bound(bounds.begin(), bounds.end(), v);
        std::size_t idx = static_cast<std::size_t>(it - bounds.begin());
        if (idx >= counts.size())
        {
            idx = counts.size() - 1;
        }
        ++counts[idx];
    }

    const std::size_t maxCount = *std::max_element(counts.begin(), counts.end());
    constexpr int kBarWidth = 40;

    std::printf("Latency histogram (log2 scale, ns):\n");
    double lower = 0.0;
    for (std::size_t i = 0; i < bounds.size(); ++i)
    {
        const double upper = bounds[i];
        const int barLen = maxCount == 0
            ? 0
            : static_cast<int>((static_cast<double>(counts[i]) / static_cast<double>(maxCount)) * kBarWidth);

        std::string bar(static_cast<std::size_t>(barLen), '#');
        std::printf("  [%9.0f - %9.0f) %-*s %zu\n",
                    lower, upper, kBarWidth, bar.c_str(), counts[i]);
        lower = upper;
    }
}
