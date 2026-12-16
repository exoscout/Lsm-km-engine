#include "lsm/db_engine.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>

int main() {
    const std::filesystem::path bench_dir = "./bench_lsm_data";
    std::filesystem::remove_all(bench_dir);

    lsm::EngineOptions opts;
    opts.data_dir = bench_dir.string();
    opts.memtable_size_limit_bytes = 256 * 1024; // 256 KB MemTable
    opts.sparse_index_interval = 16;
    opts.bloom_fp_rate = 0.01;
    opts.level0_compaction_trigger = 4;

    lsm::DBEngine db(opts);

    constexpr int kNumKeys = 50000;
    std::vector<std::string> keys;
    keys.reserve(kNumKeys);
    for (int i = 0; i < kNumKeys; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "item:%08d", i);
        keys.emplace_back(buf);
    }

    // 1. Sequential / Random Write Benchmark
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < kNumKeys; ++i) {
        db.Put(keys[i], "payload_data_block_0123456789_abcdef_" + std::to_string(i));
    }
    db.FlushMemTable();
    auto t1 = std::chrono::high_resolution_clock::now();
    double write_sec = std::chrono::duration<double>(t1 - t0).count();

    // 2. Random Existing Point Reads
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> dist(0, kNumKeys - 1);

    auto t2 = std::chrono::high_resolution_clock::now();
    int hits = 0;
    for (int i = 0; i < 20000; ++i) {
        if (db.Get(keys[dist(rng)]).found) ++hits;
    }
    auto t3 = std::chrono::high_resolution_clock::now();
    double read_hit_sec = std::chrono::duration<double>(t3 - t2).count();

    // 3. Random Missing Key Lookups (Bloom Filter Acceleration)
    auto t4 = std::chrono::high_resolution_clock::now();
    int misses = 0;
    for (int i = 0; i < 20000; ++i) {
        if (!db.Get("item:" + std::to_string(i) + "_absent").found) ++misses;
    }
    auto t5 = std::chrono::high_resolution_clock::now();
    double read_miss_sec = std::chrono::duration<double>(t5 - t4).count();

    auto stats = db.GetStats();
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "=== LSM-KV Storage Engine Benchmark (" << kNumKeys << " records) ===\n";
    std::cout << "Write Throughput : " << (kNumKeys / write_sec) << " ops/sec (" << write_sec << " s)\n";
    std::cout << "Point Read (Hit) : " << (20000.0 / read_hit_sec) << " ops/sec (hits=" << hits << ")\n";
    std::cout << "Point Read (Miss): " << (20000.0 / read_miss_sec) << " ops/sec (misses=" << misses << ")\n";
    std::cout << "Bloom Filter Negatives : " << stats.bloom_filter_negatives << " / 20000 missing lookups\n";
    std::cout << "SSTable Disk Reads     : " << stats.sstable_disk_reads << "\n";
    std::cout << "MemTable Flushes       : " << stats.memtable_flushes
              << " | Compactions: " << stats.compactions_completed << "\n";

    std::filesystem::remove_all(bench_dir);
    return 0;
}
