"use client";

import { useMemo } from "react";
import type { Side } from "@/lib/game";
import {
    FILES,
    isLight,
    kingSquare,
    pieceOf,
    placement,
    sideToMoveOf,
    squareAt,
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
export default function Board({ fen, orientation, lastMove = null, check = false }: BoardProps) {
    const pieces = useMemo(() => placement(fen), [fen]);
    const checkSquare = check ? kingSquare(pieces, sideToMoveOf(fen)) : null;
    const lastFrom = lastMove?.slice(0, 2);
    const lastTo = lastMove?.slice(2, 4);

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
            ];
            squares.push(
                <div key={sq} className={cls.filter(Boolean).join(" ")} data-square={sq}>
                    {row === 7 && <span className={styles.file}>{FILES[orientation === "white" ? col : 7 - col]}</span>}
                    {col === 0 && <span className={styles.rank}>{orientation === "white" ? 8 - row : row + 1}</span>}
                    {code && <PieceView piece={pieceOf(code)} />}
                </div>,
            );
        }
    }

    return (
        <div className={styles.board} data-orientation={orientation}>
            {squares}
        </div>
    );
}
