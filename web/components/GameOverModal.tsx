"use client";

import { useEffect, useRef } from "react";
import type { Outcome, Side } from "@/lib/game";
import Icon from "./Icon";
import PieceView from "./PieceView";
import styles from "./GameOverModal.module.css";

export interface GameOverProps {
    outcome: Outcome;
    humanSide: Side;
    /** Plies played, and the last move in SAN (for "mated with Qd8# on move 31"). */
    plies: number;
    lastSan: string | null;
    /** The side to move at the end (for stalemate). */
    toMove: Side;
    strength: string;
    onRematch: () => void;
    onNewGame: () => void;
    onExport: () => void;
    exportReady: boolean;
    onAnalyse?: () => void;
    onClose: () => void;
}

const RESULT: Record<string, string> = { "1-0": "1–0", "0-1": "0–1", "1/2-1/2": "½–½" };

/** The end of a game (design canvas "GameOverModal"). */
export default function GameOverModal(p: GameOverProps) {
    const o = p.outcome;
    const moveNo = Math.max(1, Math.ceil(p.plies / 2));
    const youWin = o.winner === p.humanSide;
    const kind = o.winner === null ? "draw" : youWin ? "win" : "loss";
    const tagText = kind === "draw" ? "Draw" : youWin ? "You win" : "Ply wins";
    const plyTo = p.toMove !== p.humanSide;
    const TEXT: Record<Outcome["reason"], [string, string]> = {
        checkmate: ["Checkmate.", youWin ? `You mated Ply with ${p.lastSan ?? "your move"} on move ${moveNo}.` : `Ply found mate with ${p.lastSan ?? "its move"} on move ${moveNo}.`],
        resignation: ["You resigned.", `Ply wins by resignation on move ${moveNo}.`],
        timeout: ["Out of time.", youWin ? `Ply’s clock ran out on move ${moveNo}.` : `Your clock ran out on move ${moveNo}.`],
        stalemate: ["Stalemate.", plyTo ? "Ply has no legal moves and isn’t in check." : "You have no legal moves and aren’t in check."],
        repetition: ["Draw by repetition.", "The same position appeared three times."],
        fifty: ["Draw by the 50-move rule.", "Fifty moves each without a capture or a pawn move."],
        insufficient: ["Insufficient material.", "Neither side has enough pieces left to deliver mate."],
    };
    const [title, sub] = TEXT[o.reason];
    const kingClass = (side: Side) => (o.winner === null ? "" : o.winner === side ? styles.up : styles.down);

    const closeRef = useRef<HTMLButtonElement>(null);
    useEffect(() => closeRef.current?.focus(), []);

    return (
        <div className={styles.backdrop} onClick={p.onClose} onKeyDown={(e) => e.key === "Escape" && p.onClose()}>
            <div role="dialog" aria-modal="true" aria-labelledby="game-over-title" className={styles.modal} onClick={(e) => e.stopPropagation()}>
                <button ref={closeRef} type="button" aria-label="Close" className={styles.close} onClick={p.onClose}>
                    <Icon name="close" size={20} />
                </button>
                <div className={styles.kings} aria-hidden="true">
                    <div className={`${styles.king} ${kingClass("white")}`}>
                        <PieceView piece={{ color: "white", type: "K" }} />
                    </div>
                    <div className={`${styles.king} ${kingClass("black")}`}>
                        <PieceView piece={{ color: "black", type: "K" }} />
                    </div>
                </div>
                <div className={styles.text}>
                    <span className={`${styles.tag} ${styles[kind]}`}>{tagText}</span>
                    <h2 id="game-over-title" className={styles.title}>
                        {title}
                    </h2>
                    <p className={styles.sub}>{sub}</p>
                </div>
                <div className={styles.chips}>
                    <span className={styles.result}>{RESULT[o.result] ?? o.result}</span>
                    <span>{moveNo === 1 ? "1 move" : `${moveNo} moves`}</span>
                    <span>Ply · {p.strength}</span>
                </div>
                <div className={styles.actions}>
                    <button type="button" className={styles.primary} onClick={p.onRematch}>
                        <Icon name="refresh" size={18} />
                        Rematch
                    </button>
                    <div className={styles.secondary}>
                        <button type="button" onClick={p.onNewGame}>
                            <Icon name="plus" size={16} />
                            New game
                        </button>
                        {p.onAnalyse && (
                            <button type="button" onClick={p.onAnalyse}>
                                <Icon name="analysis" size={16} />
                                Analyse
                            </button>
                        )}
                        <button type="button" onClick={p.onExport} disabled={!p.exportReady}>
                            <Icon name="download" size={16} />
                            Export PGN
                        </button>
                    </div>
                </div>
            </div>
        </div>
    );
}
