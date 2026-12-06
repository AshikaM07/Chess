"use client";

import { useEffect, useRef } from "react";
import type { Side } from "@/lib/game";
import { pieceName, type Piece } from "@/lib/board";
import PieceView from "./PieceView";
import styles from "./Board.module.css";

const ORDER: Piece["type"][] = ["Q", "N", "R", "B"];

/** Chooses the piece for a promotion, from the engine's legal promotion moves. */
export default function PromotionPicker({
    moves,
    color,
    onPick,
    onCancel,
}: {
    moves: string[];
    color: Side;
    onPick: (uci: string) => void;
    onCancel: () => void;
}) {
    const first = useRef<HTMLButtonElement>(null);
    useEffect(() => first.current?.focus(), []);
    const choices = ORDER.map((type) => ({ type, move: moves.find((m) => m[4] === type.toLowerCase()) })).filter(
        (c): c is { type: Piece["type"]; move: string } => c.move !== undefined,
    );
    return (
        <div
            className={styles.promotionBackdrop}
            onPointerDown={(e) => e.stopPropagation()}
            onClick={onCancel}
            onKeyDown={(e) => e.key === "Escape" && onCancel()}
        >
            <div role="dialog" aria-label="Promote to" className={styles.promotion} onClick={(e) => e.stopPropagation()}>
                {choices.map((c, i) => (
                    <button
                        key={c.type}
                        ref={i === 0 ? first : undefined}
                        type="button"
                        className={styles.promotionChoice}
                        aria-label={pieceName({ color, type: c.type })}
                        onClick={() => onPick(c.move)}
                    >
                        <PieceView piece={{ color, type: c.type }} />
                    </button>
                ))}
                <button type="button" className={styles.promotionCancel} onClick={onCancel}>
                    Cancel
                </button>
            </div>
        </div>
    );
}
