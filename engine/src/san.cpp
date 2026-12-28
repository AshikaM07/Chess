#include "san.h"

#include <algorithm>
#include <cctype>

namespace San {

namespace {
std::vector<std::string> lenientForms(const BitBoard &b, const Move &m, const std::vector<Move> &legal);
}  // namespace

std::string sanBase(const BitBoard &b, const Move &m, const std::vector<Move> &legal) {
    static const char kLetters[] = "PNBRQK";
    const PieceType pt = typeOfPiece(b.pieceAt(m.from()));
    if (m.isCastle()) return m.flag() == KING_CASTLE ? "O-O" : "O-O-O";
    std::string san;
    const std::string to = squareToStr(m.to());
    if (pt == PAWN) {
        if (m.isCapture()) {
            san += static_cast<char>('a' + fileOf(m.from()));
            san += 'x';
        }
        san += to;
        if (m.isPromotion()) {
            san += '=';
            san += kLetters[m.promoType()];
        }
        return san;
    }
    san += kLetters[pt];
    // Other pieces of the same type that can also go to this square.
    bool other = false, sameFile = false, sameRank = false;
    for (const Move &o : legal) {
        if (o == m || o.to() != m.to() || o.from() == m.from()) continue;
        if (typeOfPiece(b.pieceAt(o.from())) != pt) continue;
        other = true;
        if (fileOf(o.from()) == fileOf(m.from())) sameFile = true;
        if (rankOf(o.from()) == rankOf(m.from())) sameRank = true;
    }
    if (other) {
        if (!sameFile) san += static_cast<char>('a' + fileOf(m.from()));
        else if (!sameRank) san += static_cast<char>('1' + rankOf(m.from()));
        else san += squareToStr(m.from());
    }
    if (m.isCapture()) san += 'x';
    san += to;
    return san;
}

// One move in SAN, with "+" or "#". Makes the move on `b` (the caller
// passes a copy).
std::string toSan(BitBoard &b, const Move &m, const std::vector<Move> &legal) {
    std::string san = sanBase(b, m, legal);
    b.makeMove(m);
    if (b.inCheck(b.sideToMove())) san += b.generateLegalMoves().empty() ? '#' : '+';
    return san;
}

// A SAN as written in a PGN, tidied for matching: check and annotation
// marks (+ # ! ?) and "e.p." removed, "0-0" read as "O-O", a promotion
// without "=" ("e8Q") given one, the promotion letter upper-cased.
std::string tidySan(std::string s) {
    const size_t ep = s.find("e.p.");
    if (ep != std::string::npos) s.erase(ep, 4);
    while (!s.empty() && (s.back() == '+' || s.back() == '#' || s.back() == '!' || s.back() == '?')) s.pop_back();
    if (s == "0-0") s = "O-O";
    if (s == "0-0-0") s = "O-O-O";
    if (s.size() >= 3 && s[0] >= 'a' && s[0] <= 'h') {
        char last = static_cast<char>(std::toupper(static_cast<unsigned char>(s.back())));
        if (last == 'Q' || last == 'R' || last == 'B' || last == 'N') {
            const char before = s[s.size() - 2];
            if (before == '=') s.back() = last;
            else if (before >= '1' && before <= '8') s = s.substr(0, s.size() - 1) + "=" + last;
        }
    }
    return s;
}

namespace {

// The forms a lenient reader accepts for move `m` besides its SAN: the
// piece letter plus the target with any disambiguation, or none (an
// under-specified SAN then matches several moves and is ambiguous); and
// every form with or without "x".
std::vector<std::string> lenientForms(const BitBoard &b, const Move &m, const std::vector<Move> &legal) {
    std::vector<std::string> forms;
    const std::string base = sanBase(b, m, legal);
    forms.push_back(base);
    const PieceType pt = typeOfPiece(b.pieceAt(m.from()));
    if (pt != PAWN && !m.isCastle()) {
        static const char kLetters[] = "PNBRQK";
        const std::string piece(1, kLetters[pt]);
        const std::string to = squareToStr(m.to());
        const std::string from = squareToStr(m.from());
        const std::string x = m.isCapture() ? "x" : "";
        for (const std::string &d : {std::string(), from.substr(0, 1), from.substr(1, 1), from}) {
            forms.push_back(piece + d + x + to);
        }
    }
    const size_t n = forms.size();
    for (size_t i = 0; i < n; i++) {
        std::string noX = forms[i];
        noX.erase(std::remove(noX.begin(), noX.end(), 'x'), noX.end());
        forms.push_back(noX);
    }
    return forms;
}

}  // namespace

Read fromSan(const BitBoard &b, const std::vector<Move> &legal, const std::string &san, Move &out) {
    const std::string want = tidySan(san);
    // Exact: the engine's own SAN.
    for (const Move &m : legal) {
        if (sanBase(b, m, legal) == want) {
            out = m;
            return Read::OK;
        }
    }
    // Lenient: over- or under-specified, or "x" left out.
    std::string wantNoX = want;
    wantNoX.erase(std::remove(wantNoX.begin(), wantNoX.end(), 'x'), wantNoX.end());
    int matches = 0;
    for (const Move &m : legal) {
        const std::vector<std::string> forms = lenientForms(b, m, legal);
        if (std::find(forms.begin(), forms.end(), want) != forms.end() ||
            std::find(forms.begin(), forms.end(), wantNoX) != forms.end()) {
            if (matches == 0) out = m;
            matches++;
        }
    }
    if (matches == 0) return Read::ILLEGAL;
    return matches > 1 ? Read::AMBIGUOUS : Read::OK;
}

}  // namespace San
