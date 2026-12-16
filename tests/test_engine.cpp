#include "lsm/db_engine.hpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

void TestBloomFilter() {
    lsm::BloomFilter bf(1000, 0.01);
    for (int i = 0; i < 1000; ++i) {
        bf.Add("user:" + std::to_string(i));
    }
    for (int i = 0; i < 1000; ++i) {
        assert(bf.MightContain("user:" + std::to_string(i)));
    }
    int false_positives = 0;
    for (int i = 1000; i < 2000; ++i) {
        if (bf.MightContain("user:" + std::to_string(i))) {
            ++false_positives;
        }
    }
    assert(false_positives < 30); // Expect ~10 (< 3%)
    std::cout << "[PASS] TestBloomFilter (FP rate: " << (false_positives / 10.0) << "%)\n";
}

void TestFlushCompactionAndTombstones() {
    const std::filesystem::path dir = "./test_lsm_data";
    std::filesystem::remove_all(dir);

    lsm::EngineOptions opts;
    opts.data_dir = dir.string();
    opts.memtable_size_limit_bytes = 2048; // Small limit to trigger frequent flushes
    opts.level0_compaction_trigger = 3;

    {
        lsm::DBEngine db(opts);
        for (int i = 0; i < 300; ++i) {
            char key[32];
            snprintf(key, sizeof(key), "key_%04d", i);
            db.Put(key, "value_initial_" + std::to_string(i));
        }
        // Overwrite and delete subset
        for (int i = 0; i < 100; ++i) {
            char key[32];
            snprintf(key, sizeof(key), "key_%04d", i);
            db.Put(key, "value_updated_" + std::to_string(i));
        }
        for (int i = 100; i < 150; ++i) {
            char key[32];
            snprintf(key, sizeof(key), "key_%04d", i);
            db.Delete(key);
        }

        db.FlushMemTable();
        db.TriggerCompaction();

        // Verify point lookups
        assert(db.Get("key_0050").value == "value_updated_50");
        assert(!db.Get("key_0125").found);
        assert(db.Get("key_0250").value == "value_initial_250");

        // Verify Bloom filter rejects missing keys without disk reads
        auto before = db.GetStats();
        assert(!db.Get("key_0150_missing").found);
        auto after = db.GetStats();
        assert(after.bloom_filter_negatives > before.bloom_filter_negatives);

        // Verify range scan
        auto scan = db.Scan("key_0098", "key_0103");
        assert(scan.size() == 2); // 0098 and 0099 exist; 0100..0103 were deleted
    }

    // Reopen database from disk to verify SSTable + WAL recovery
    {
        lsm::DBEngine reopened(opts);
        assert(reopened.Get("key_0050").value == "value_updated_50");
        assert(!reopened.Get("key_0125").found);
        assert(reopened.Get("key_0250").value == "value_initial_250");
    }

    std::filesystem::remove_all(dir);
    std::cout << "[PASS] TestFlushCompactionAndTombstones\n";
}

void TestWALCrashRecovery() {
    const std::filesystem::path dir = "./test_wal_recovery";
    std::filesystem::remove_all(dir);

    lsm::EngineOptions opts;
    opts.data_dir = dir.string();
    opts.memtable_size_limit_bytes = 1024 * 1024; // Keep writes in MemTable + WAL

    {
        lsm::DBEngine db(opts);
        db.Put("session:101", "active");
        db.Put("session:102", "pending");
        db.Delete("session:101");
        // Simulate process exit without flushing MemTable
    }

    {
        lsm::DBEngine recovered(opts);
        assert(!recovered.Get("session:101").found);
        assert(recovered.Get("session:102").found);
        assert(recovered.Get("session:102").value == "pending");
    }

    std::filesystem::remove_all(dir);
    std::cout << "[PASS] TestWALCrashRecovery\n";
}

int main() {
    TestBloomFilter();
    TestFlushCompactionAndTombstones();
    TestWALCrashRecovery();
    std::cout << "All unit & recovery tests passed!\n";
    return 0;
}
