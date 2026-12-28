// Human-move records from a Lichess PGN stream (DESIGN.md, Phase 5,
// "Weeks 3-4: data"). Reads PGN on stdin, e.g.
//
//   zstd -dc lichess_db_standard_rated_2026-10.pgn.zst
//       | human_extract --out DIR --quota-positions 2000000
//
// and writes DIR/b<band>/shard_NNNNN.bin (src: tools/human_pgn.h, 64-byte
// records). Stops, exit 0, once every band has its quota (positions and/or
// games). Input that ends first exits 3: more input can be appended and the
// run resumed.
//
// Resumable: every --checkpoint-games games (and at the end) it flushes the
// shards and writes DIR/state.txt: the input byte offset just past the last
// game read, the counts, and each band's current shard and its size. A
// restart with the same settings skips that many input bytes, cuts each
// band's current shard back to its saved size, and goes on, so a kill at any
// moment loses nothing and duplicates nothing. Different settings: refused.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "human_pgn.h"

namespace fs = std::filesystem;

namespace {

struct Band {
    long long games = 0, positions = 0;
    int shard = 0;
    long long shardGames = 0;
    unsigned long long shardBytes = 0;
    std::ofstream file;
};

struct State {
    unsigned long long offset = 0;
    long long gamesRead = 0;
    long long reasons[static_cast<int>(Human::Reason::COUNT)] = {};
};

std::string settingsLine(const Human::Filter &f, long long qPos, long long qGames, int shardGames) {
    std::ostringstream s;
    s << "settings bands";
    for (int b : f.bands) s << ' ' << b;
    s << " width " << f.width << " skip " << f.skipPlies << " quota_positions " << qPos << " quota_games " << qGames
      << " shard_games " << shardGames;
    return s.str();
}

fs::path shardPath(const fs::path &out, int centre, int shard) {
    char name[32];
    std::snprintf(name, sizeof name, "shard_%05d.bin", shard);
    return out / ("b" + std::to_string(centre)) / name;
}

void usage() {
    std::cerr << "usage: human_extract --out DIR [--quota-positions N] [--quota-games N] [--bands 1100,1300,...]\n"
                 "                     [--width 50] [--skip-plies 10] [--shard-games 10000] [--checkpoint-games 2000]\n"
                 "PGN on stdin. Exit 0: every quota filled; 3: input ended first; 1: error.\n";
}

}  // namespace

int main(int argc, char **argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);  // byte offsets must count every byte
#endif
    std::ios::sync_with_stdio(false);
    Human::Filter filter;
    fs::path out;
    long long quotaPositions = 0, quotaGames = 0;
    int shardGames = 10000, checkpointGames = 2000;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                usage();
                std::exit(1);
            }
            return argv[++i];
        };
        if (a == "--out") out = value();
        else if (a == "--quota-positions") quotaPositions = std::stoll(value());
        else if (a == "--quota-games") quotaGames = std::stoll(value());
        else if (a == "--width") filter.width = std::stoi(value());
        else if (a == "--skip-plies") filter.skipPlies = std::stoi(value());
        else if (a == "--shard-games") shardGames = std::stoi(value());
        else if (a == "--checkpoint-games") checkpointGames = std::stoi(value());
        else if (a == "--bands") {
            filter.bands.clear();
            std::stringstream ss(value());
            std::string b;
            while (std::getline(ss, b, ',')) filter.bands.push_back(std::stoi(b));
        } else {
            usage();
            return 1;
        }
    }
    if (out.empty() || (quotaPositions <= 0 && quotaGames <= 0) || filter.bands.empty() || shardGames <= 0 ||
        checkpointGames <= 0) {
        usage();
        return 1;
    }
    fs::create_directories(out);
    const std::string settings = settingsLine(filter, quotaPositions, quotaGames, shardGames);
    State st;
    std::vector<Band> bands(filter.bands.size());

    // Resume.
    const fs::path statePath = out / "state.txt";
    if (fs::exists(statePath)) {
        std::ifstream in(statePath);
        std::string line;
        std::getline(in, line);
        if (line != settings) {
            std::cerr << "refusing: " << statePath.string() << " was written with other settings:\n  " << line
                      << "\nnow:\n  " << settings << "\n";
            return 1;
        }
        while (std::getline(in, line)) {
            std::istringstream ls(line);
            std::string key;
            ls >> key;
            if (key == "offset") ls >> st.offset;
            else if (key == "games_read") ls >> st.gamesRead;
            else if (key == "reason") {
                std::string name;
                long long n;
                ls >> name >> n;
                for (int r = 0; r < static_cast<int>(Human::Reason::COUNT); r++)
                    if (name == Human::reasonName(static_cast<Human::Reason>(r))) st.reasons[r] = n;
            } else if (key == "band") {
                size_t i;
                int centre;
                ls >> i >> centre;
                if (i >= bands.size() || filter.bands[i] != centre) return 1;
                std::string k;
                ls >> k >> bands[i].games >> k >> bands[i].positions >> k >> bands[i].shard >> k >>
                    bands[i].shardGames >> k >> bands[i].shardBytes;
            }
        }
        // Cut each band's current shard back to what the state counts.
        for (size_t i = 0; i < bands.size(); i++) {
            const fs::path p = shardPath(out, filter.bands[i], bands[i].shard);
            if (fs::exists(p) && fs::file_size(p) != bands[i].shardBytes) fs::resize_file(p, bands[i].shardBytes);
        }
        // Skip the input already read.
        unsigned long long left = st.offset;
        std::vector<char> buf(1 << 20);
        while (left > 0) {
            const std::streamsize n = static_cast<std::streamsize>(std::min<unsigned long long>(left, buf.size()));
            std::cin.read(buf.data(), n);
            if (std::cin.gcount() != n) {
                std::cerr << "input ended before the saved offset " << st.offset << "\n";
                return 3;
            }
            left -= static_cast<unsigned long long>(n);
        }
        std::cerr << "resuming at byte " << st.offset << ", " << st.gamesRead << " games read\n";
    }
    for (size_t i = 0; i < bands.size(); i++) {
        const fs::path p = shardPath(out, filter.bands[i], bands[i].shard);
        fs::create_directories(p.parent_path());
        bands[i].file.open(p, std::ios::binary | std::ios::app);
    }

    auto full = [&](const Band &b) {
        return (quotaPositions > 0 && b.positions >= quotaPositions) || (quotaGames > 0 && b.games >= quotaGames);
    };
    auto allFull = [&]() {
        for (const Band &b : bands)
            if (!full(b)) return false;
        return true;
    };
    auto checkpoint = [&]() {
        for (Band &b : bands) b.file.flush();
        const fs::path tmp = out / "state.tmp";
        {
            std::ofstream s(tmp, std::ios::trunc);
            s << settings << "\n";
            s << "offset " << st.offset << "\n";
            s << "games_read " << st.gamesRead << "\n";
            for (int r = 0; r < static_cast<int>(Human::Reason::COUNT); r++)
                s << "reason " << Human::reasonName(static_cast<Human::Reason>(r)) << ' ' << st.reasons[r] << "\n";
            for (size_t i = 0; i < bands.size(); i++)
                s << "band " << i << ' ' << filter.bands[i] << " games " << bands[i].games << " positions "
                  << bands[i].positions << " shard " << bands[i].shard << " shard_games " << bands[i].shardGames
                  << " shard_bytes " << bands[i].shardBytes << "\n";
        }
        fs::rename(tmp, statePath);
    };

    if (allFull()) {
        checkpoint();
        return 0;
    }
    Human::Reader reader(std::cin, st.offset);
    Human::Game game;
    std::vector<Human::Record> records;
    long long sinceCheckpoint = 0;
    while (reader.next(game)) {
        st.gamesRead++;
        Human::HeaderInfo info;
        Human::Reason r = Human::checkHeaders(game.headers, filter, info);
        if (r == Human::Reason::OK && full(bands[info.band])) {
            // The band has its quota: counted as read, not kept.
        } else if (r == Human::Reason::OK) {
            records.clear();
            r = Human::extractGame(game, info, filter, records);
            if (r == Human::Reason::OK) {
                Band &b = bands[info.band];
                for (const Human::Record &rec : records)
                    b.file.write(reinterpret_cast<const char *>(rec.data()), Human::kRecordBytes);
                b.games++;
                b.positions += static_cast<long long>(records.size());
                b.shardGames++;
                b.shardBytes += records.size() * Human::kRecordBytes;
                if (b.shardGames >= shardGames) {
                    b.file.close();
                    b.shard++;
                    b.shardGames = 0;
                    b.shardBytes = 0;
                    b.file.open(shardPath(out, filter.bands[info.band], b.shard), std::ios::binary | std::ios::app);
                }
            }
        }
        st.reasons[static_cast<int>(r)]++;
        st.offset = reader.offset();
        if (++sinceCheckpoint >= checkpointGames) {
            checkpoint();
            sinceCheckpoint = 0;
        }
        if (allFull()) break;
    }
    checkpoint();
    for (size_t i = 0; i < bands.size(); i++)
        std::cerr << "band " << filter.bands[i] << ": " << bands[i].games << " games, " << bands[i].positions
                  << " positions\n";
    std::cerr << st.gamesRead << " games read, byte " << st.offset << "\n";
    return allFull() ? 0 : 3;
}
