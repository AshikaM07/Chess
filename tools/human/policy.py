"""The human-move model's data and network (DESIGN.md, Phase 5, "Weeks 5-9").

Reads human_prep's output (engine/tools/human_prep.h: 96-byte records from
the side to move's view, and each record's legal moves as policy indices)
and builds the input planes on the GPU, batch by batch:

  0-11  the mover's P N B R Q K, then the opponent's (one-hot squares)
  12    Black to move (the board is mirrored for Black)
  13-16 castling: own king side, own queen side, opponent's, opponent's
  17    en passant target square
  18    the position came earlier in the game (repetition)
  19-20 mover's and opponent's rating, (r - 1500) / 400
  21-24 clock (zero unless clock=True): t_mover / base and t_opp / base
        clipped to [0, 2], inc / base, log(1 + t_mover) / log(1 + 1800)

The output is 4,168 logits (human_prep.h's policy index); illegal moves are
masked to -inf before the softmax.
"""
from __future__ import annotations

import hashlib
import math
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import torch
from torch import nn

PREP = 96
POLICY = 4168
PLANES = 25
BANDS = (1100, 1300, 1500, 1700, 1900)


@dataclass
class Data:
    prep: torch.Tensor      # [N, 96] uint8
    legal: torch.Tensor     # [L] int16, every record's legal moves in order
    offsets: torch.Tensor   # [N] int64, where each record's legal moves start
    counts: torch.Tensor    # [N] int64
    files: list

    def __len__(self):
        return self.prep.shape[0]

    def u16(self, at: int, idx=None) -> torch.Tensor:
        p = self.prep if idx is None else self.prep[idx]
        return p[:, at].long() | (p[:, at + 1].long() << 8)


def load(root: Path, device="cpu") -> Data:
    """Every b<band>/shard_*.prep under root (sorted), with its .legal."""
    preps, legals, files = [], [], []
    for p in sorted(root.glob("b*/shard_*.prep")):
        rec = np.fromfile(p, dtype=np.uint8).reshape(-1, PREP)
        leg = np.fromfile(p.with_suffix(".legal"), dtype=np.uint16)
        if int(rec[:, 85].astype(np.int64).sum()) != len(leg):
            raise ValueError(f"{p}: legal-move counts don't match {p.with_suffix('.legal').name}")
        preps.append(rec)
        legals.append(leg)
        files.append((p, len(rec)))
    if not preps:
        raise FileNotFoundError(f"no .prep files under {root}")
    prep = torch.from_numpy(np.concatenate(preps))
    legal = torch.from_numpy(np.concatenate(legals).astype(np.int16))
    counts = prep[:, 85].long()
    offsets = torch.cumsum(counts, 0) - counts
    return Data(prep.to(device), legal.to(device), offsets.to(device), counts.to(device), files)


def game_ids(data: Data) -> np.ndarray:
    """Each record's Lichess id as a uint64 (its 8 bytes)."""
    return data.prep[:, 88:96].cpu().numpy().copy().view("<u8").ravel()


def validation_mask(data: Data, every: int = 20) -> torch.Tensor:
    """Split by game: a game is in validation if the first 8 bytes of
    BLAKE2b(its 8-byte Lichess id), as a little-endian integer, are 0 mod
    `every` (5% by default). Every position of a game goes the same way."""
    ids = game_ids(data)
    uniq, inv = np.unique(ids, return_inverse=True)
    pick = np.array([int.from_bytes(hashlib.blake2b(int(u).to_bytes(8, "little"), digest_size=8).digest(),
                                    "little") % every == 0 for u in uniq], dtype=bool)
    return torch.from_numpy(pick[inv.ravel()]).to(data.prep.device)


def planes(data: Data, idx: torch.Tensor, clock: bool) -> torch.Tensor:
    p = data.prep[idx]
    b = p.shape[0]
    dev = p.device
    x = torch.zeros(b, PLANES, 64, device=dev)
    sq = p[:, :64].long()
    x[:, 0:12] = (sq.unsqueeze(1) == torch.arange(1, 13, device=dev).view(1, 12, 1)).float()
    x[:, 12] = ((p[:, 84] >> 2) & 1).float().unsqueeze(1)
    for i in range(4):
        x[:, 13 + i] = ((p[:, 64] >> i) & 1).float().unsqueeze(1)
    ep = p[:, 65].long()
    has = ep > 0
    if has.any():
        rows = torch.nonzero(has).squeeze(1)
        x[rows, 17, 40 + ep[rows] - 1] = 1.0
    x[:, 18] = p[:, 66].float().unsqueeze(1)
    x[:, 19] = ((data.u16(70, idx).float() - 1500) / 400).unsqueeze(1)
    x[:, 20] = ((data.u16(72, idx).float() - 1500) / 400).unsqueeze(1)
    if clock:
        base = data.u16(78, idx).float().clamp(min=1)
        tm, to, inc = data.u16(74, idx).float(), data.u16(76, idx).float(), data.u16(80, idx).float()
        x[:, 21] = (tm / base).clamp(0, 2).unsqueeze(1)
        x[:, 22] = (to / base).clamp(0, 2).unsqueeze(1)
        x[:, 23] = (inc / base).unsqueeze(1)
        x[:, 24] = (torch.log1p(tm) / math.log1p(1800)).unsqueeze(1)
    return x.view(b, PLANES, 8, 8)


def legal_mask(data: Data, idx: torch.Tensor) -> torch.Tensor:
    """[B, POLICY] additive mask: 0 on legal moves, -inf elsewhere."""
    b = idx.shape[0]
    dev = data.prep.device
    counts = data.counts[idx]
    starts = data.offsets[idx]
    rows = torch.repeat_interleave(torch.arange(b, device=dev), counts)
    first = torch.repeat_interleave(torch.cumsum(counts, 0) - counts, counts)
    pos = torch.arange(int(counts.sum()), device=dev) - first + torch.repeat_interleave(starts, counts)
    m = torch.full((b, POLICY), float("-inf"), device=dev)
    m[rows, data.legal[pos].long()] = 0.0
    return m


class Block(nn.Module):
    def __init__(self, c):
        super().__init__()
        self.c1, self.b1 = nn.Conv2d(c, c, 3, padding=1, bias=False), nn.BatchNorm2d(c)
        self.c2, self.b2 = nn.Conv2d(c, c, 3, padding=1, bias=False), nn.BatchNorm2d(c)

    def forward(self, x, gamma=None, beta=None):
        y = torch.relu(self.b1(self.c1(x)))
        y = self.b2(self.c2(y))
        if gamma is not None:  # FiLM: the rating scales and shifts the block's output
            y = y * (1 + gamma[:, :, None, None]) + beta[:, :, None, None]
        return torch.relu(x + y)


# Leela-style move planes (the conv head): 73 planes per from-square, the
# move's shape from the mover's view: 56 queen-line moves (8 directions x
# distance 1-7), 8 knight moves, 9 underpromotions (direction x N/B/R).
DIRS = ((0, 1), (1, 1), (1, 0), (1, -1), (0, -1), (-1, -1), (-1, 0), (-1, 1))  # (file, rank) steps
KNIGHT = ((1, 2), (2, 1), (2, -1), (1, -2), (-1, -2), (-2, -1), (-2, 1), (-1, 2))
MOVE_PLANES = 73


def conv_policy_map() -> torch.Tensor:
    """For each of the 4,168 policy classes, its index into the conv head's
    flattened [73, 64] output (plane * 64 + from-square), or 73 * 64 (a
    constant column) for a from-to pair no piece can ever move (always
    illegal, so always masked)."""
    dummy = MOVE_PLANES * 64
    m = torch.full((POLICY,), dummy, dtype=torch.long)
    for frm in range(64):
        for to in range(64):
            df, dr = to % 8 - frm % 8, to // 8 - frm // 8
            plane = None
            if (df, dr) in KNIGHT:
                plane = 56 + KNIGHT.index((df, dr))
            elif (df, dr) != (0, 0) and (df == 0 or dr == 0 or abs(df) == abs(dr)):
                dist = max(abs(df), abs(dr))
                plane = DIRS.index((df // dist, dr // dist)) * 7 + dist - 1
            if plane is not None:
                m[frm * 64 + to] = plane * 64 + frm
    for ff in range(8):  # underpromotions: a pawn on the 7th rank (square 48 + file)
        for d in range(3):
            for piece in range(3):
                m[4096 + (ff * 3 + d) * 3 + piece] = (64 + d * 3 + piece) * 64 + 48 + ff
    return m


class Net(nn.Module):
    """Residual CNN: a 3x3 stem, `blocks` residual blocks of `filters`
    (with film=True, each block's output is also scaled and shifted by a
    small network of the two ratings), then a policy head:
      fc:   a 1x1 conv to 32 planes and a linear layer to the 4,168 logits
            (run 1; 8.5M of its 9.0M weights);
      conv: a 3x3 conv (filters) and a 1x1 conv to 73 move planes, gathered
            into the 4,168 classes by conv_policy_map (Leela's layout)."""

    def __init__(self, blocks=6, filters=64, head="fc", film=False):
        super().__init__()
        self.head_kind = head
        self.film = None
        if film:
            # The two rating inputs (planes 19-20, read back from the input, so
            # changing those planes changes the FiLM too) -> a per-block,
            # per-filter scale and shift. The last layer starts at zero: the
            # net starts as the same net without FiLM.
            self.film = nn.Sequential(nn.Linear(2, 32), nn.ReLU(), nn.Linear(32, blocks * 2 * filters))
            nn.init.zeros_(self.film[2].weight)
            nn.init.zeros_(self.film[2].bias)
        self.n_blocks, self.filters = blocks, filters
        self.stem = nn.Sequential(nn.Conv2d(PLANES, filters, 3, padding=1, bias=False), nn.BatchNorm2d(filters),
                                  nn.ReLU())
        self.blocks = nn.Sequential(*[Block(filters) for _ in range(blocks)])
        if head == "fc":
            self.head = nn.Sequential(nn.Conv2d(filters, 32, 1, bias=False), nn.BatchNorm2d(32), nn.ReLU())
            self.fc = nn.Linear(32 * 64, POLICY)
        elif head == "conv":
            self.head = nn.Sequential(nn.Conv2d(filters, filters, 3, padding=1, bias=False),
                                      nn.BatchNorm2d(filters), nn.ReLU(), nn.Conv2d(filters, MOVE_PLANES, 1))
            self.register_buffer("move_map", conv_policy_map(), persistent=False)
        else:
            raise ValueError(f"head {head!r}")

    def forward(self, x):
        h = self.stem(x)
        if self.film is None:
            h = self.blocks(h)
        else:
            gb = self.film(x[:, 19:21, 0, 0]).view(x.shape[0], self.n_blocks, 2, self.filters)
            for i, blk in enumerate(self.blocks):
                h = blk(h, gb[:, i, 0], gb[:, i, 1])
        h = self.head(h)
        if self.head_kind == "fc":
            return self.fc(h.flatten(1))
        flat = torch.cat([h.flatten(1), h.new_zeros(h.shape[0], 1)], 1)  # + the constant column
        return flat[:, self.move_map]
