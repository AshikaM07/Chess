// human_prep --in DIR --out DIR2 (DESIGN.md, Phase 5): for every
// DIR/b<band>/shard_NNNNN.bin of 64-byte human records, writes
// DIR2/b<band>/shard_NNNNN.prep (96-byte records, human_prep.h) and
// shard_NNNNN.legal (each record's legal moves as uint16 policy indices,
// in record order; the counts are in the .prep records). A record that
// can't be prepared stops the tool (exit 1): the extractor already checked
// every move, so that would be a bug.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "human_prep.h"

namespace fs = std::filesystem;

int main(int argc, char **argv) {
    fs::path in, out;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        if (a == "--in") in = argv[i + 1];
        else if (a == "--out") out = argv[i + 1];
    }
    if (in.empty() || out.empty()) {
        std::cerr << "usage: human_prep --in DIR --out DIR2\n";
        return 1;
    }
    long long records = 0, files = 0;
    std::vector<fs::path> shards;
    for (const auto &e : fs::recursive_directory_iterator(in))
        if (e.is_regular_file() && e.path().extension() == ".bin" &&
            e.path().filename().string().rfind("shard_", 0) == 0)
            shards.push_back(e.path());
    std::sort(shards.begin(), shards.end());
    for (const fs::path &p : shards) {
        const fs::path rel = fs::relative(p, in);
        fs::path prep = out / rel, leg = out / rel;
        prep.replace_extension(".prep");
        leg.replace_extension(".legal");
        fs::create_directories(prep.parent_path());
        std::ifstream f(p, std::ios::binary);
        std::ofstream fp(prep.string() + ".tmp", std::ios::binary), fl(leg.string() + ".tmp", std::ios::binary);
        Human::Record r;
        Human::PrepRecord pr;
        std::vector<std::string> seen;
        std::vector<uint16_t> legal;
        char lastId[8] = {};
        long long n = 0;
        while (f.read(reinterpret_cast<char *>(r.data()), Human::kRecordBytes)) {
            if (std::memcmp(lastId, r.data() + 52, 8) != 0) {
                seen.clear();
                std::memcpy(lastId, r.data() + 52, 8);
            }
            legal.clear();
            if (!Human::prepare(r, seen, pr, legal)) {
                std::cerr << p.string() << ": record " << n << " can't be prepared\n";
                return 1;
            }
            fp.write(reinterpret_cast<const char *>(pr.data()), Human::kPrepBytes);
            fl.write(reinterpret_cast<const char *>(legal.data()), static_cast<std::streamsize>(legal.size() * 2));
            n++;
        }
        fp.close();
        fl.close();
        fs::rename(prep.string() + ".tmp", prep);
        fs::rename(leg.string() + ".tmp", leg);
        records += n;
        files++;
    }
    std::cerr << files << " shards, " << records << " records\n";
    return 0;
}
