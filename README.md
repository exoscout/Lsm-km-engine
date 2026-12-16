# LSM-KV: Log-Structured Merge-Tree Storage Engine (C++20)

A persistent, thread-safe, embedded Key-Value storage engine built from scratch in modern **C++20**, inspired by **LevelDB** and **RocksDB**. Designed for high-throughput write ingestion, crash durability, and bounded-latency point/range queries.

## Architecture Overview

```
                     +-----------------------+
  PUT / DEL -------> |  Write-Ahead Log (WAL)|  (CRC32-verified append-only log)
         |           +-----------------------+
         v
  +--------------+
  |   MemTable   |  (In-memory Red-Black Tree / std::map)
  +--------------+
         |  Flush when size >= threshold
         v
  +----------------------------------------------------------+
  | Level 0 SSTables (Immutable, overlapping key ranges)     |
  +----------------------------------------------------------+
         |  Leveled Compaction (Merge-sort + Tombstone GC)
         v
  +----------------------------------------------------------+
  | Level 1 SSTables (Immutable, disjoint sorted key ranges) |
  +----------------------------------------------------------+
```

## Core Engineering Features

- **Write-Ahead Log (WAL) with CRC32 Checksums:** Every mutation (`PUT` / `DELETE`) is appended to a binary log with a 32-bit CRC checksum before modifying memory, enabling deterministic crash recovery and safe truncation of partial tail writes.
- **Sorted MemTable & Immutable SSTables:** Buffers writes in an $O(\log N)$ balanced tree and flushes sorted runs to disk as immutable Sorted String Tables (`SSTable`) with binary footers and magic-number validation.
- **Kirsch-Mitzenmacher Bloom Filters:** Each SSTable embeds a serialized Bloom filter using double hashing, eliminating ~99% of unnecessary disk seeks on negative lookups.
- **Sparse In-Memory Indexing:** Samples every $k$-th key offset during SSTable serialization, enabling $O(\log M)$ binary search in RAM followed by a tightly bounded sequential disk scan.
- **Leveled Compaction & Tombstone Garbage Collection:** Merges overlapping Level-0 SSTables into sorted Level-1 runs, deduplicating stale key versions via monotonic sequence numbers and reclaiming deleted tombstone space.
- **Thread-Safe Concurrency:** Uses `std::shared_mutex` (reader-writer locking) to allow concurrent point/range reads alongside serialized writes.

## Build & Run

```bash
# Configure and compile in Release mode
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Run unit & crash-recovery test suite
./build/lsm_tests

# Run throughput & Bloom filter benchmark (50,000 keys)
./build/lsm_bench

# Launch interactive CLI
./build/lsm_cli ./my_db_data
```

## Interactive CLI Example

```text
lsm> PUT user:1001 {"name":"Digvijay","role":"SDE"}
OK
lsm> GET user:1001
{"name":"Digvijay","role":"SDE"}
lsm> SCAN user:1000 user:2000
user:1001 => {"name":"Digvijay","role":"SDE"}
lsm> FLUSH
Flushed MemTable to L0 SSTable.
lsm> STATS
```
