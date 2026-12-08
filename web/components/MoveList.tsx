"use client";

import { useLayoutEffect, useRef, useState, type CSSProperties } from "react";
import Icon from "./Icon";
import styles from "./MoveList.module.css";

export interface MoveListProps {
    /** The moves in SAN (or UCI where the SAN isn't known yet). */
    moves: readonly string[];
    /** The move whose position is shown (0-based), or -1 for the start position. */
    current: number;
    /** Ply is thinking: a pulsing cell after the last move. */
    pending?: boolean;
    /** The move number of the first move, and whether Black makes it (FEN starts). */
    firstMoveNo?: number;
    blackFirst?: boolean;
    /**
     * Rows visible at once: the list scrolls (earlier moves above), kept on
     * the current move. All rows, no scrolling of its own, when undefined.
     */
    maxRows?: number;
    /** Show the position after move `index` (0-based). */
    onSelect: (index: number) => void;
}

interface Cell {
    index: number;
    text: string;
}

/** The move list (design canvas "MoveList"): every move is a button that shows its position. */
export default function MoveList({ moves, current, pending = false, firstMoveNo = 1, blackFirst = false, maxRows, onSelect }: MoveListProps) {
    const box = useRef<HTMLDivElement>(null);
    const [above, setAbove] = useState(false);
    // Rows of [white, black] cells; a black-first game starts with an empty white cell.
    const cells: (Cell | null)[] = [...(blackFirst ? [null] : []), ...moves.map((text, index) => ({ index, text }))];
    const rows: { no: number; white: Cell | null; black: Cell | null }[] = [];
    for (let i = 0; i < cells.length; i += 2) rows.push({ no: firstMoveNo + i / 2, white: cells[i] ?? null, black: cells[i + 1] ?? null });
    if (pending) {
        const last = rows[rows.length - 1];
        if (last && !last.black && (last.white || blackFirst)) last.black = { index: -2, text: "…" };
        else rows.push({ no: firstMoveNo + rows.length, white: { index: -2, text: "…" }, black: null });
    }

    // Keep the current move's row in view inside the box (the last row when
    // the current move is the latest, so Ply's "…" shows too). Only the box
    // scrolls, never the page.
    const count = rows.length;
    useLayoutEffect(() => {
        const el = box.current;
        if (!el || maxRows === undefined) return;
        const latest = current >= moves.length - 1;
        const row = latest ? el.lastElementChild : el.querySelector('[aria-current="step"]')?.parentElement;
        if (!(row instanceof HTMLElement)) return;
        const top = row.offsetTop;
        const bottom = top + row.offsetHeight;
        if (top < el.scrollTop) el.scrollTop = top;
        else if (bottom > el.scrollTop + el.clientHeight) el.scrollTop = bottom - el.clientHeight;
        setAbove(el.scrollTop > 0);
    }, [current, count, moves.length, maxRows]);

    if (!rows.length) return <p className={styles.empty}>No moves yet.</p>;

    const cell = (c: Cell | null) =>
        !c ? (
            <span />
        ) : c.index === -2 ? (
            <span className={styles.pending} aria-label="Ply is thinking">
                …
            </span>
        ) : (
            <button
                type="button"
                className={`${styles.move} ${c.index === current ? styles.current : ""}`}
                aria-current={c.index === current ? "step" : undefined}
                aria-label={`Move ${Math.floor(((blackFirst ? 1 : 0) + c.index) / 2) + firstMoveNo}${((blackFirst ? 1 : 0) + c.index) % 2 ? " for Black" : " for White"}: ${c.text}`}
                onClick={() => onSelect(c.index)}
            >
                {c.text}
            </button>
        );
    return (
        <div
            ref={box}
            className={`${styles.list} ${maxRows !== undefined ? styles.scroll : ""} ${above ? styles.above : ""}`}
            style={maxRows !== undefined ? ({ "--rows": maxRows } as CSSProperties) : undefined}
            onScroll={maxRows !== undefined ? (e) => setAbove(e.currentTarget.scrollTop > 0) : undefined}
            data-testid="move-list"
        >
            {rows.map((r) => (
                <div key={r.no} className={styles.row}>
                    <span className={styles.no}>{r.no}.</span>
                    {cell(r.white)}
                    {cell(r.black)}
                </div>
            ))}
        </div>
    );
}

/**
 * First / previous / next / last under the move list, with "Move 12 of
 * 24", and a "Back to game" button while a past position is shown.
 */
export function MoveNav({
    ply,
    total,
    onGo,
    live,
    onBackToGame,
    label,
}: {
    /** The position shown: plies played to reach it. */
    ply: number;
    total: number;
    onGo: (ply: number) => void;
    /** Whether the live position is shown; when false a "Back to game" button appears. */
    live?: boolean;
    onBackToGame?: () => void;
    /** What the middle says instead of "Move N of M" (Analysis on a phone: "12… Qd7"). */
    label?: string;
}) {
    return (
        <div className={styles.nav} aria-label="Move navigation">
            <button type="button" aria-label="First position" onClick={() => onGo(0)} disabled={ply === 0}>
                <Icon name="first" size={20} />
            </button>
            <button type="button" aria-label="Previous move" onClick={() => onGo(ply - 1)} disabled={ply === 0}>
                <Icon name="chevL" size={20} />
            </button>
            <span className={styles.where} aria-live="polite">
                {label ?? (total ? `Move ${ply} of ${total}` : "Start position")}
            </span>
            {live === false && onBackToGame ? (
                <button type="button" className={styles.back} onClick={onBackToGame}>
                    Back to game
                </button>
            ) : null}
            <button type="button" aria-label="Next move" onClick={() => onGo(ply + 1)} disabled={ply >= total}>
                <Icon name="chevR" size={20} />
            </button>
            <button type="button" aria-label="Last position" onClick={() => onGo(total)} disabled={ply >= total}>
                <Icon name="last" size={20} />
            </button>
        </div>
    );
}
