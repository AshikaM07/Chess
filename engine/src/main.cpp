// perft_divide CLI: run `perft_divide <depth> [fen]` to see the node count
// contributed by each legal root move. Useful for bisecting perft mismatches
// against a known-good engine (e.g. Stockfish's `go perft <depth>`).
#include <iostream>
#include "board.h"
#include "perft.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        std::cout << "Usage: perft_divide <depth> [fen]\n";
        return 1;
    }

    int depth = std::stoi(argv[1]);
    std::string fen = (argc >= 3) ? argv[2] : "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

    Board board;
    if (!board.setFromFEN(fen)) {
        std::cout << "Invalid FEN\n";
        return 1;
    }

    board.print();
    std::cout << "\n";
    perftDivide(board, depth);
    return 0;
}
