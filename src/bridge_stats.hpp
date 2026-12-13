#pragma once

#include <atomic>
#include <cstdint>

// Buffers and queued callbacks can outlive the bridge. Counters do not retain it.
struct BridgeStats {
    std::atomic<int64_t> objects{0};
    std::atomic<int64_t> buffers{0};
    std::atomic<int64_t> bytes{0};
    std::atomic<int64_t> pending_jobs{0};
    std::atomic<int64_t> dropped_jobs{0};
    std::atomic<int64_t> active_jobs{0};
    std::atomic<int64_t> pending_notifications{0};
    std::atomic<int64_t> undeliverable_notifications{0};
    std::atomic<int64_t> dropped_notifications{0};
};
