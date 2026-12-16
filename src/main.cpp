#include "lsm/db_engine.hpp"
#include <iostream>
#include <sstream>
#include <string>

void PrintHelp() {
    std::cout << "Commands:\n"
              << "  PUT <key> <value>       Insert or update a key-value pair\n"
              << "  GET <key>               Retrieve value for a key\n"
              << "  DEL <key>               Delete a key (writes tombstone)\n"
              << "  SCAN <start> <end>      Range scan [start, end] inclusive\n"
              << "  FLUSH                   Force flush active MemTable to L0 SSTable\n"
              << "  COMPACT                 Force L0 -> L1 Leveled Compaction\n"
              << "  STATS                   Display storage engine telemetry\n"
              << "  EXIT                    Exit CLI\n";
}

int main(int argc, char* argv[]) {
    lsm::EngineOptions opts;
    if (argc > 1) {
        opts.data_dir = argv[1];
    }

    lsm::DBEngine db(opts);
    std::cout << "=== LSM-Tree Key-Value Storage Engine (C++20) ===\n";
    std::cout << "Data directory: " << opts.data_dir << "\n";
    PrintHelp();

    std::string line;
    while (std::cout << "\nlsm> " && std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        if (cmd == "PUT" || cmd == "put") {
            std::string key, val;
            iss >> key;
            std::getline(iss >> std::ws, val);
            if (key.empty() || val.empty()) {
                std::cout << "Usage: PUT <key> <value>\n";
                continue;
            }
            db.Put(key, val);
            std::cout << "OK\n";
        } else if (cmd == "GET" || cmd == "get") {
            std::string key;
            iss >> key;
            if (key.empty()) {
                std::cout << "Usage: GET <key>\n";
                continue;
            }
            auto res = db.Get(key);
            if (res.found) {
                std::cout << res.value << "\n";
            } else {
                std::cout << "(nil)\n";
            }
        } else if (cmd == "DEL" || cmd == "del") {
            std::string key;
            iss >> key;
            if (key.empty()) {
                std::cout << "Usage: DEL <key>\n";
                continue;
            }
            db.Delete(key);
            std::cout << "OK\n";
        } else if (cmd == "SCAN" || cmd == "scan") {
            std::string start_k, end_k;
            iss >> start_k >> end_k;
            if (start_k.empty() || end_k.empty()) {
                std::cout << "Usage: SCAN <start_key> <end_key>\n";
                continue;
            }
            auto rows = db.Scan(start_k, end_k);
            if (rows.empty()) {
                std::cout << "(empty range)\n";
            } else {
                for (const auto& [k, v] : rows) {
                    std::cout << k << " => " << v << "\n";
                }
            }
        } else if (cmd == "FLUSH" || cmd == "flush") {
            db.FlushMemTable();
            std::cout << "Flushed MemTable to L0 SSTable.\n";
        } else if (cmd == "COMPACT" || cmd == "compact") {
            db.TriggerCompaction();
            std::cout << "Compaction completed.\n";
        } else if (cmd == "STATS" || cmd == "stats") {
            auto s = db.GetStats();
            std::cout << "Puts: " << s.total_puts
                      << " | Deletes: " << s.total_deletes
                      << " | Gets: " << s.total_gets << "\n"
                      << "Bloom Negatives (Disk Seeks Saved): " << s.bloom_filter_negatives
                      << " | SSTable Disk Reads: " << s.sstable_disk_reads << "\n"
                      << "Flushes: " << s.memtable_flushes
                      << " | Compactions: " << s.compactions_completed << "\n"
                      << "MemTable Bytes: " << s.active_memtable_bytes
                      << " | L0 SSTables: " << s.l0_sstable_count
                      << " | L1 SSTables: " << s.l1_sstable_count << "\n";
        } else if (cmd == "HELP" || cmd == "help") {
            PrintHelp();
        } else if (cmd == "EXIT" || cmd == "exit" || cmd == "QUIT") {
            break;
        } else {
            std::cout << "Unknown command. Type HELP for usage.\n";
        }
    }
    return 0;
}
