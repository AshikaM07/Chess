#pragma once
// Human-move data from Lichess PGNs (DESIGN.md, Phase 5, "Weeks 3-4: data"):
// the header filters, the move text with its clocks, and one 64-byte record
// per kept position. Used by tools/human_extract.cpp and its unit tests;
// moves are read with the engine's own SAN code (src/san.h).
#include <array>
#include <cstdint>
#include <istream>
#include <map>
#include <string>
#include <vector>

namespace Human {

// One position, 64 bytes, little-endian:
//   bytes  0-31  the board, src/packed.h's record (score 0; result from
//                White's view; halfmove clock; fullmove number)
//   bytes 32-33  the move played: from | to << 6 | promotion << 12
//                (promotion: 0 none, else the PieceType, 1 N .. 4 Q)
//   bytes 34-35  the mover's rating        36-37  the opponent's rating
//   bytes 38-39  the mover's time left before the move, seconds
//   bytes 40-41  the opponent's time left at that moment, seconds
//   bytes 42-43  time spent on the move, seconds (analysis only, never an
//                input: it depends on the move)
//   bytes 44-45  base time, seconds          46-47  increment, seconds
//   byte  48     band index (into Filter::bands)
//   byte  49     flags: bit 0 rapid (else blitz); bit 1 the game ended on
//                time
//   bytes 50-51  ply of this move, from 1 (White's first move)
//   bytes 52-59  the game's Lichess id (8 characters from the Site header)
//   bytes 60-63  zero
constexpr int kRecordBytes = 64;
using Record = std::array<uint8_t, kRecordBytes>;

struct Filter {
    std::vector<int> bands{1100, 1300, 1500, 1700, 1900};
    int width = 50;      // both ratings within centre +- width, same band
    int skipPlies = 10;  // positions before ply skipPlies + 1 are not kept
};

// Why a game was left out (or OK). Header reasons first, then move-text ones.
enum class Reason {
    OK,
    NOT_BLITZ_OR_RAPID,  // Event isn't "Rated Blitz ..." or "Rated Rapid ..."
    BOT,                 // a BOT title on either side
    TERMINATION,         // not "Normal" or "Time forfeit" (abandoned, ...)
    TIME_CONTROL,        // missing, unreadable, or base 0
    NOT_STANDARD,        // a Variant, SetUp or FEN header
    BAND,                // ratings missing, or not both in one band
    NO_ID,               // no 8-character game id in Site
    NO_CLOCK,            // a move without [%clk]
    BAD_MOVE,            // a SAN that is illegal or ambiguous here
    BAD_RESULT,          // no 1-0, 0-1 or 1/2-1/2
    COUNT
};
const char *reasonName(Reason r);

struct Game {
    std::map<std::string, std::string> headers;
    std::string movetext;
    uint64_t startOffset = 0;  // byte offset of the game's first header line
    uint64_t endOffset = 0;    // byte offset just past the game
};

// Header filters only (cheap: no moves read). On OK sets `band` (an index
// into filter.bands), the time control and whether it is rapid.
struct HeaderInfo {
    int band = -1;
    int base = 0, inc = 0;
    bool rapid = false;
    bool timeForfeit = false;
    int whiteElo = 0, blackElo = 0;
    std::string id;
};
Reason checkHeaders(const std::map<std::string, std::string> &headers, const Filter &filter, HeaderInfo &info);

// "0:02:59" or "0:00:09.4" -> whole seconds (the fraction dropped); -1 if
// unreadable.
int parseClock(const std::string &s);

// Reads the whole game: every move with its clock, the records for plies
// after filter.skipPlies appended to `out` (nothing appended unless OK).
Reason extractGame(const Game &game, const HeaderInfo &info, const Filter &filter, std::vector<Record> &out);

// Splits a PGN stream into games, counting bytes so a run can resume at a
// game boundary. A game is returned only once its result token has been read
// (a file cut mid-game, as a partial download is, never yields a half game).
class Reader {
public:
    explicit Reader(std::istream &in, uint64_t startOffset = 0) : in_(in), offset_(startOffset) {}
    bool next(Game &game);
    uint64_t offset() const { return offset_; }  // just past the last game returned
private:
    std::istream &in_;
    uint64_t offset_;    // just past the last complete game
    uint64_t readPos_ = 0;
    bool readPosSet_ = false;
    std::string pending_;  // a header line read ahead, belonging to the next game
    uint64_t pendingStart_ = 0;
};

}  // namespace Human
