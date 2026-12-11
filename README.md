# Exchange Matching Engine

A single-instrument limit order book with price-time priority, written in C++20.

## Features

- Order types: Limit, Market, IOC, FOK, plus cancel
- Deterministic: one matching thread, same input gives the same trades
- Lock-free single-producer / single-consumer queue in front of the matcher
- GoogleTest unit tests and a randomized comparison against a naive reference book

## Design

| Concern | Choice |
| --- | --- |
| Price levels | Array indexed by integer tick over a fixed price range |
| Best bid / ask | Two-level occupancy bitmap |
| Time priority | Intrusive doubly linked list per level |
| Order storage | Preallocated pool with a free list |
| Cancel by id | Hash map from order id to pool slot |

## Build and test

Needs CMake 3.20+, a C++20 compiler and GoogleTest.

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/me_bench
```

## Benchmark

Apple M1, macOS 26.5.2, Apple clang 21, Release build, 5M synthetic operations
(limit, cancel, market, IOC, FOK), typical of five runs:

| Measure | Result |
| --- | --- |
| Throughput, direct calls | 23-25 M ops/sec |
| Throughput, through the SPSC queue | 19-20 M ops/sec |
| Engine latency p50 / p99 | 42 ns / 125 ns |
| Engine latency p99.9 | 0.2-0.8 µs |

These measure the in-process matching core only: no network, parsing or
persistence. The clock on this machine ticks about every 42 ns, so the lowest
percentiles are coarse. Threads are not pinned.

## Known limitations

- One instrument per engine instance
- No modify (cancel and resubmit) and no self-trade prevention
- The id map allocates on insert; a preallocated open-addressing map is the next step
