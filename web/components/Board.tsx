"use client";

import { useMemo, useState } from "react";
import type { Side } from "@/lib/game";
import {
    FILES,
    isLight,
    kingSquare,
    movableSquares,
    pieceOf,
    placement,
    sideToMoveOf,
    squareAt,
    targetsFrom,
    type Square,
} from "@/lib/board";
import PieceView from "./PieceView";
import styles from "./Board.module.css";

export interface BoardProps {
    /** The position to show (only the placement and side to move are read). */
    fen: string;
    /** Legal moves in UCI, from the engine; empty when nothing may move. */
    legalMoves: readonly string[];
    orientation: Side;
    /** False while the engine thinks or the game is over. */
    interactive: boolean;
    lastMove?: string | null;
    /** The side to move is in check. */
    check?: boolean;
    onMove: (uci: string) => void;
}

/**
 * The chess board. It knows nothing about the engine: it shows a FEN and
 * reports a move from the legal moves it was given.
 */
export default function Board({ fen, legalMoves, orientation, interactive, lastMove = null, check = false, onMove }: BoardProps) {
    const pieces = useMemo(() => placement(fen), [fen]);
    const checkSquare = check ? kingSquare(pieces, sideToMoveOf(fen)) : null;
    const lastFrom = lastMove?.slice(0, 2);
    const lastTo = lastMove?.slice(2, 4);

    // The selected square, remembered with the position it was chosen in:
    // a new position (a move by either side) clears it.
    const [selection, setSelection] = useState<{ fen: string; square: Square } | null>(null);
    const selected = interactive && selection?.fen === fen ? selection.square : null;
    const movable = useMemo(() => (interactive ? movableSquares(legalMoves) : new Set<Square>()), [interactive, legalMoves]);
    const targets = useMemo(() => (selected ? targetsFrom(legalMoves, selected) : new Map<Square, string[]>()), [legalMoves, selected]);

    const play = (moves: string[]) => {
        // Several moves to one square are promotions; the picker comes with
        // the next step, until then a queen.
        const move = moves.find((m) => m.length === 4 || m.endsWith("q")) ?? moves[0]!;
        setSelection(null);
        onMove(move);
    };

    // Tap-to-move: tap a piece that can move, then one of its targets.
    // Tapping another movable piece switches to it; anything else clears.
    const tap = (sq: Square) => {
        if (!interactive) return;
        const moves = targets.get(sq);
        if (moves) play(moves);
        else if (movable.has(sq) && sq !== selected) setSelection({ fen, square: sq });
        else setSelection(null);
    };

    const squares = [];
    for (let row = 0; row < 8; row++) {
        for (let col = 0; col < 8; col++) {
            const sq: Square = squareAt(row, col, orientation);
            const code = pieces.get(sq);
            const cls = [
                styles.square,
                isLight(sq) ? styles.light : styles.dark,
                sq === lastFrom || sq === lastTo ? styles.lastMove : "",
                sq === checkSquare ? styles.inCheck : "",
                sq === selected ? styles.selected : "",
                movable.has(sq) ? styles.movable : "",
                targets.has(sq) ? styles.target : "",
                targets.has(sq) && code ? styles.capture : "",
            ];
            squares.push(
                <button
                    type="button"
                    key={sq}
                    className={cls.filter(Boolean).join(" ")}
                    data-square={sq}
                    tabIndex={-1}
                    onClick={() => tap(sq)}
                >
                    {row === 7 && <span className={styles.file}>{FILES[orientation === "white" ? col : 7 - col]}</span>}
                    {col === 0 && <span className={styles.rank}>{orientation === "white" ? 8 - row : row + 1}</span>}
                    {code && <PieceView piece={pieceOf(code)} />}
                </button>,
            );
        }
    }

    return (
        <div className={styles.board} data-orientation={orientation}>
            {squares}
        </div>
    );
}
