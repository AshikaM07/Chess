#include "nnue.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#include "nnue_simd.h"

namespace NNUE {

namespace {

uint32_t get32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
int16_t get16(const uint8_t *p) {
    return static_cast<int16_t>(static_cast<uint16_t>(p[0] | p[1] << 8));
}

}  // namespace

std::unique_ptr<Network> load(const std::vector<uint8_t> &bytes, std::string &error) {
    if (bytes.size() != static_cast<size_t>(kFileBytes)) {
        error = "net file is " + std::to_string(bytes.size()) + " bytes, expected " + std::to_string(kFileBytes);
        return nullptr;
    }
    if (std::memcmp(bytes.data(), "PLYNNUE1", 8) != 0) {
        error = "not a Ply net file (bad magic)";
        return nullptr;
    }
    const uint8_t *p = bytes.data() + 8;
    const uint32_t want[6] = {1, kInputs, kHidden, QA, QB, kScale};
    const char *names[6] = {"version", "inputs", "hidden", "QA", "QB", "scale"};
    for (int i = 0; i < 6; i++, p += 4) {
        if (get32(p) != want[i]) {
            error = std::string("net header: ") + names[i] + " is " + std::to_string(get32(p)) +
                    ", expected " + std::to_string(want[i]);
            return nullptr;
        }
    }
    auto net = std::make_unique<Network>();
    for (auto &x : net->w1) x = get16(p), p += 2;
    for (auto &x : net->b1) x = get16(p), p += 2;
    for (auto &x : net->w2) x = get16(p), p += 2;
    net->b2 = static_cast<int32_t>(get32(p));
    return net;
}

std::unique_ptr<Network> loadFile(const std::string &path, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "can't open " + path;
        return nullptr;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return load(bytes, error);
}

void refresh(const Network &net, const BitBoard &board, Accumulator &acc) {
    acc.v[WHITE] = net.b1;
    acc.v[BLACK] = net.b1;
    for (int s = 0; s < 64; s++) {
        const Piece p = board.pieceAt(static_cast<Square>(s));
        if (p != NO_PIECE) addPiece(net, acc, p, s);
    }
}

void addPiece(const Network &net, Accumulator &acc, Piece piece, int square) {
    for (int persp = 0; persp < 2; persp++) {
        const int16_t *row = net.w1.data() + featureIndex(static_cast<Color>(persp), piece, square) * kHidden;
        int16_t *a = acc.v[persp].data();
        for (int i = 0; i < kHidden; i++) a[i] = static_cast<int16_t>(a[i] + row[i]);
    }
}

void removePiece(const Network &net, Accumulator &acc, Piece piece, int square) {
    for (int persp = 0; persp < 2; persp++) {
        const int16_t *row = net.w1.data() + featureIndex(static_cast<Color>(persp), piece, square) * kHidden;
        int16_t *a = acc.v[persp].data();
        for (int i = 0; i < kHidden; i++) a[i] = static_cast<int16_t>(a[i] - row[i]);
    }
}

int32_t forwardScalar(const Network &net, const Accumulator &acc, Color stm) {
    int32_t sum = net.b2;
    const int16_t *us = acc.v[stm].data(), *them = acc.v[stm ^ 1].data();
    for (int i = 0; i < kHidden; i++) {
        sum += static_cast<int32_t>(std::clamp<int16_t>(us[i], 0, QA)) * net.w2[i];
        sum += static_cast<int32_t>(std::clamp<int16_t>(them[i], 0, QA)) * net.w2[kHidden + i];
    }
    return sum;
}

int32_t forward(const Network &net, const Accumulator &acc, Color stm) {
#ifdef PLY_NNUE_SIMD
    return Simd::forward(net, acc, stm);
#else
    return forwardScalar(net, acc, stm);
#endif
}

const char *simdPath() {
#ifdef PLY_NNUE_SIMD
    return PLY_NNUE_SIMD;
#else
    return "scalar";
#endif
}

int evaluate(const Network &net, const BitBoard &board) {
    Accumulator acc;
    refresh(net, board, acc);
    return toCentipawns(forward(net, acc, board.sideToMove()));
}

}  // namespace NNUE
