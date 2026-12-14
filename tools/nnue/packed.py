"""The NNUE training-data record (engine/src/packed.h), read with numpy (DESIGN.md, Phase 4,
"Training data"). The layout is engine/src/packed.h's: change both together.

Score and result are stored FROM WHITE'S POINT OF VIEW; `to_side_to_move`
gives the trainer's view (the side to move's score and result).
"""
from __future__ import annotations

import numpy as np

RECORD_BYTES = 32

RECORD = np.dtype([
    ("occ", "<u8"),          # occupancy, bit s = square s (a1 = 0)
    ("pieces", "u1", 16),    # 4-bit piece codes, low nibble first
    ("flags", "u1"),         # bit 0: Black to move; bits 1-4: castling
    ("ep", "u1"),            # en passant file + 1, or 0
    ("score", "<i2"),        # centipawns, White's point of view
    ("result", "u1"),        # 2 White won, 1 draw, 0 Black won
    ("halfmove", "u1"),
    ("fullmove", "<u2"),
])
assert RECORD.itemsize == RECORD_BYTES

WHITE_WIN, DRAW, BLACK_WIN = 2, 1, 0
PIECE_CHARS = "PNBRQKpnbrqk"  # Piece in types.h: colour * 6 + type


def read(path) -> np.ndarray:
    """All records of a file, as a structured array (memory-mapped)."""
    size = np.memmap(path, dtype=np.uint8, mode="r").size
    if size % RECORD_BYTES:
        raise ValueError(f"{path}: {size} bytes is not a whole number of records")
    return np.memmap(path, dtype=RECORD, mode="r")


def black_to_move(records: np.ndarray) -> np.ndarray:
    return (records["flags"] & 1).astype(bool)


def to_side_to_move(records: np.ndarray):
    """(score, result) from the side to move's point of view: score in
    centipawns, result 1.0 win, 0.5 draw, 0.0 loss."""
    black = black_to_move(records)
    score = records["score"].astype(np.int32)
    result = records["result"].astype(np.float32) / 2.0  # White's: 1, 0.5, 0
    return np.where(black, -score, score), np.where(black, 1.0 - result, result)


def piece_squares(rec) -> list[tuple[int, int]]:
    """(square, piece code) for every piece of one record."""
    occ = int(rec["occ"])
    out, i = [], 0
    for sq in range(64):
        if occ >> sq & 1:
            byte = int(rec["pieces"][i // 2])
            out.append((sq, byte >> 4 if i % 2 else byte & 0xF))
            i += 1
    return out


def to_fen(rec) -> str:
    board = [None] * 64
    for sq, piece in piece_squares(rec):
        board[sq] = PIECE_CHARS[piece]
    rows = []
    for rank in range(7, -1, -1):
        row, empty = "", 0
        for file in range(8):
            p = board[rank * 8 + file]
            if p is None:
                empty += 1
            else:
                row += (str(empty) if empty else "") + p
                empty = 0
        rows.append(row + (str(empty) if empty else ""))
    flags = int(rec["flags"])
    black = flags & 1
    castling = "".join(c for bit, c in zip((2, 4, 8, 16), "KQkq") if flags & bit) or "-"
    ep = int(rec["ep"])
    ep_str = "-" if ep == 0 else "abcdefgh"[ep - 1] + ("3" if black else "6")
    return (f"{'/'.join(rows)} {'b' if black else 'w'} {castling} {ep_str} "
            f"{int(rec['halfmove'])} {int(rec['fullmove'])}")
