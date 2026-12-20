#pragma once
#include <atomic>
#include <cstdint>
// 0: normal, 1: edge recovery, 2: brief relief after a completed turn.
inline std::atomic<int> jolly_edge_expression{0};
inline std::atomic<int64_t> jolly_relief_until_ms{0};
