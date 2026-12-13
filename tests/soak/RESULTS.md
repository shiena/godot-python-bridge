# PythonBridge benchmark results

These short runs used the Godot 4.8 headless editor capped at 60 FPS and NumPy 2.3.5 on one x86_64 machine. Windows used CPython 3.12.10 and Linux under WSL used CPython 3.12.3. Run the [benchmark commands](../../README.md#streaming-and-function-call-benchmarks) on the deployment machine before choosing queue sizes or a frame budget.

## Calling Python from GDScript

`call_bench` computes `3 * i + 1` for 16,384 integers per round. It warms up each mode, rotates the order over nine rounds and verifies each checksum. Times include reading the results in GDScript. The batch test prepares input arrays before timing.

| Method | Windows µs/item | Linux (WSL) µs/item |
| --- | ---: | ---: |
| Compile the name on every call | 3.555 | 3.857 |
| Reuse the compiled name (default) | 1.042 | 0.881 |
| Save a callable and use `invoke()` | 0.916 | 0.713 |
| Process 256 values per call | 0.089 | 0.090 |

The default lookup improved median throughput by 3.41× on Windows and 4.38× on Linux for this small function. A saved callable keeps the original binding. Use the default lookup when the function can change.

## Moving data from NumPy to Godot

`stream_bench` checks that each view shares the NumPy address, then times the explicit copy to an `Image` or `PackedVector3Array`. Times exclude input allocation and rendering. Each entry is the median of three cycle medians, with 30 image samples or 20 point samples per cycle after warm-up.

| Input | Windows view µs | Windows copy ms | Linux (WSL) view µs | Linux (WSL) copy ms |
| --- | ---: | ---: | ---: | ---: |
| 1920 × 1080 RGB8 | 3 | 0.782 | 2 | 0.234 |
| 3840 × 2160 RGB8 | 12 | 3.136 | 9 | 1.559 |
| 1 million XYZ float32 points | 10 | 1.939 | 5 | 0.836 |
| 10 million XYZ float32 points | 42 | 20.645 | 32 | 29.931 |

Copying ten million points exceeded the 16.67 ms budget for a 60 FPS frame on both systems. In the other direction, creating a NumPy view of a prebuilt one-million-point `PackedVector3Array` took a median of 2 µs on both systems across 100 samples.

## Delivery from a Python thread

Each fixed-rate run lasted two seconds. The sender and receiver used Python's monotonic performance counter. Latency includes the receiver's call to read the clock and excludes the subsequent image conversion. The table shows received counts and the 95th percentile among delivered events. All missing events matched the queue's drop counter, and the final event arrived in every run.

| Workload | Sent | Windows received | Windows p95 ms | Linux (WSL) received | Linux (WSL) p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Notifications, 30 Hz | 60 | 60 | 16.605 | 60 | 15.770 |
| Notifications, 60 Hz | 120 | 120 | 15.739 | 120 | 15.038 |
| Notifications, 120 Hz | 240 | 240 | 15.687 | 240 | 15.201 |
| Notifications, 1,000 Hz | 2,000 | 973 | 7.564 | 970 | 7.650 |
| Notifications, single burst | 1,000 | 8 | 0.103 | 8 | 0.128 |
| 1080p RGB8, 30 Hz | 60 | 60 | 15.173 | 60 | 14.709 |
| 1080p RGB8, 60 Hz | 120 | 120 | 15.126 | 118 | 16.600 |

Notifications used `QUEUE_DROP_OLDEST` with eight slots. Under overload, discarding older events reduces the measured latency of survivors. Images used `QUEUE_KEEP_LATEST` and a deep copy of the reused source array. This policy replaced two pending images at 60 Hz on Linux.

Separately, submitting 120 jobs at one per frame with a 33 ms sleep per job kept the waiting queue at one or fewer with `QUEUE_KEEP_LATEST`. Windows dropped 69 jobs and Linux dropped 59. Both completed the final job.

## Resident memory

The bridge reported zero live buffers after each copy cycle and after image delivery. The external supervisor sampled process RSS approximately every 25 ms throughout `stream_bench`.

| Process RSS (MiB) | Before copies | After cycle 1 | After cycle 2 | After cycle 3 | Sampled peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| Windows | 123.62 | 123.79 | 123.83 | 123.87 | 467.19 |
| Linux (WSL) | 147.35 | 181.66 | 181.66 | 181.66 | 524.92 |

Linux retained about 34 MiB above baseline after the first cycle. The next two readings were unchanged. Three cycles cannot establish long-term memory stability. These runs did not cover ARM64, exported projects or 8-hour and 24-hour workloads.
