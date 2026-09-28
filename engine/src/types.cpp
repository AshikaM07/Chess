#include "types.h"

std::string squareToStr(Square s) {
    if (s == NO_SQUARE) return "-";
    std::string out;
    out += char('a' + fileOf(s));
    out += char('1' + rankOf(s));
    return out;
}

Square strToSquare(const std::string &s) {
    if (s == "-" || s.size() < 2) return NO_SQUARE;
    int file = s[0] - 'a';
    int rank = s[1] - '1';
    if (!onBoard(file, rank)) return NO_SQUARE;
    return makeSquare(file, rank);
}

std::string moveToUCI(const Move &m) {
    std::string out = squareToStr(m.from()) + squareToStr(m.to());
    if (m.isPromotion()) {
        switch (m.promoType()) {
            case KNIGHT: out += 'n'; break;
            case BISHOP: out += 'b'; break;
            case ROOK: out += 'r'; break;
            case QUEEN: out += 'q'; break;
            default: break;
        }
    }
    return out;
}
