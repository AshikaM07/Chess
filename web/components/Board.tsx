"use client";

import { useEffect, useLayoutEffect, useMemo, useRef, useState, type KeyboardEvent as ReactKeyboardEvent, type PointerEvent as ReactPointerEvent } from "react";
import type { Side } from "@/lib/game";
import {
    FILES,
    isLight,
    kingSquare,
    movableSquares,
    pieceName,
    pieceOf,
    placement,
    screenOf,
    sideToMoveOf,
    squareAt,
    targetsFrom,
    type Square,
} from "@/lib/board";
import PieceView from "./PieceView";
import PromotionPicker from "./PromotionPicker";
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
    /** An arrow over the board (Ply's best move while analysing), as UCI. */
    arrow?: string | null;
    onMove: (uci: string) => void;
    /**
     * Your move, but the legal moves for this position haven't arrived yet
     * (asked for after every move). Taps meanwhile are kept, at most two,
     * and replayed when they arrive: a tap right after Ply's move isn't lost.
     */
    waiting?: boolean;
}

/** A pointer is down on a movable piece; past DRAG_START px it becomes a drag. */
interface Press {
    pointerId: number;
    from: Square;
    startX: number;
    startY: number;
    dragging: boolean;
    /** The piece was already selected when pressed: a tap on it deselects. */
    wasSelected: boolean;
}

const DRAG_START = 4;

/**
 * The chess board. It knows nothing about the engine: it shows a FEN and
 * reports a move from the legal moves it was given. Moves are made by
 * tapping (a piece, then a target) or by dragging; promotions open a picker.
 */
export default function Board({ fen, legalMoves, orientation, interactive, lastMove = null, check = false, arrow = null, onMove, waiting = false }: BoardProps) {
    const pieces = useMemo(() => placement(fen), [fen]);
    const checkSquare = check ? kingSquare(pieces, sideToMoveOf(fen)) : null;
    const lastFrom = lastMove?.slice(0, 2);
    const lastTo = lastMove?.slice(2, 4);

    // Selection, drag and promotion are remembered with the position they
    // belong to: a new position (a move by either side) clears them. The
    // position is the placement and side to move only: after a move Play
    // shows a preview FEN until the engine's answer, whose move counters and
    // en passant field differ, and a tap made in between was thrown away.
    const pos = fen.split(" ").slice(0, 2).join(" ");
    const [selection, setSelection] = useState<{ pos: string; square: Square } | null>(null);
    const [dragFrom, setDragFrom] = useState<{ pos: string; square: Square } | null>(null);
    const [promotion, setPromotion] = useState<{ pos: string; moves: string[] } | null>(null);
    const selected = interactive && selection?.pos === pos ? selection.square : null;
    const dragging = interactive && dragFrom?.pos === pos ? dragFrom.square : null;
    const promoting = interactive && promotion?.pos === pos ? promotion.moves : null;

    const movable = useMemo(() => (interactive ? movableSquares(legalMoves) : new Set<Square>()), [interactive, legalMoves]);
    const targets = useMemo(() => (selected ? targetsFrom(legalMoves, selected) : new Map<Square, string[]>()), [legalMoves, selected]);

    const boardRef = useRef<HTMLDivElement>(null);
    const ghostRef = useRef<HTMLDivElement>(null);
    const press = useRef<Press | null>(null);
    /** The square whose press the pointer handlers dealt with (its click then does nothing). */
    const claimed = useRef<Square | null>(null);
    /** Taps made while waiting for the legal moves, with their position (at most two). */
    const early = useRef<{ pos: string; squares: Square[] } | null>(null);
    const lastPointer = useRef({ x: 0, y: 0 });

    const play = (moves: string[]) => {
        setSelection(null);
        if (moves.length > 1) setPromotion({ pos, moves });  // the same from/to: a promotion
        else onMove(moves[0]!);
    };

    // Tap-to-move: tap a piece that can move, then one of its targets.
    // Tapping another movable piece switches to it; anything else clears.
    const tap = (sq: Square, wasSelected = sq === selected) => {
        if (!interactive) return;
        const moves = targets.get(sq);
        if (moves) play(moves);
        else if (movable.has(sq) && !wasSelected) setSelection({ pos, square: sq });
        else setSelection(null);
    };

    /** The square under a pointer position, from the board's box (null if outside). */
    const squareAtPoint = (x: number, y: number): Square | null => {
        const r = boardRef.current?.getBoundingClientRect();
        if (!r || r.width === 0) return null;
        const col = Math.floor(((x - r.left) / r.width) * 8);
        const row = Math.floor(((y - r.top) / r.height) * 8);
        return row >= 0 && row < 8 && col >= 0 && col < 8 ? squareAt(row, col, orientation) : null;
    };

    const moveGhost = (x: number, y: number) => {
        const r = boardRef.current?.getBoundingClientRect();
        const ghost = ghostRef.current;
        if (!r || !ghost) return;
        const size = r.width / 8;
        ghost.style.width = ghost.style.height = `${size}px`;
        ghost.style.transform = `translate(${x - r.left - size / 2}px, ${y - r.top - size / 2}px)`;
    };

    // The ghost exists only from the render that starts the drag: put it
    // under the pointer before it is painted.
    useLayoutEffect(() => {
        if (dragging) moveGhost(lastPointer.current.x, lastPointer.current.y);
    });

    const onPointerDown = (e: ReactPointerEvent<HTMLDivElement>) => {
        claimed.current = null;
        if (promoting || e.button > 0) return;
        const sq = (e.target as HTMLElement).closest<HTMLElement>("[data-square]")?.dataset.square ?? null;
        if (!sq) return;
        if (!interactive) {
            // Waiting for the legal moves: keep the tap now, not at its click,
            // which can come after they've arrived (run 48103169239: the
            // press came 2 ms before them, the click 16 ms after).
            if (waiting) {
                keep(sq);
                claimed.current = sq;
            }
            return;
        }
        if (!movable.has(sq)) {
            // Not a piece of ours: a tap, unless it's a target.
            press.current = null;
            return;
        }
        claimed.current = sq;
        press.current = { pointerId: e.pointerId, from: sq, startX: e.clientX, startY: e.clientY, dragging: false, wasSelected: sq === selected };
        setSelection({ pos, square: sq });
        boardRef.current?.setPointerCapture?.(e.pointerId);
    };

    const onPointerMove = (e: ReactPointerEvent<HTMLDivElement>) => {
        const p = press.current;
        if (!p || p.pointerId !== e.pointerId) return;
        lastPointer.current = { x: e.clientX, y: e.clientY };
        if (!p.dragging && Math.hypot(e.clientX - p.startX, e.clientY - p.startY) > DRAG_START) {
            p.dragging = true;
            setDragFrom({ pos, square: p.from });
        }
        if (p.dragging) moveGhost(e.clientX, e.clientY);
    };

    const onPointerUp = (e: ReactPointerEvent<HTMLDivElement>) => {
        const p = press.current;
        press.current = null;
        if (!p || p.pointerId !== e.pointerId) return;
        boardRef.current?.releasePointerCapture?.(e.pointerId);
        if (!p.dragging) {
            // A tap on our own piece: select it, or deselect if it already was.
            if (p.wasSelected) setSelection(null);
            return;
        }
        setDragFrom(null);
        const to = squareAtPoint(e.clientX, e.clientY);
        const moves = to ? targetsFrom(legalMoves, p.from).get(to) : undefined;
        if (moves) play(moves);
        else if (to !== p.from) setSelection(null);  // dropped off target: cancel
    };

    const onPointerCancel = () => {
        press.current = null;
        setDragFrom(null);
    };

    // Clicks: from the keyboard (Enter / Space on a focused square), and
    // taps on squares that a pointer press didn't claim (targets, empty
    // squares, the opponent's pieces). A press the pointer handlers dealt
    // with (selected, or kept while waiting) is claimed: its click does
    // nothing more.
    const keep = (sq: Square) => {
        const kept = early.current?.pos === pos ? early.current.squares : [];
        early.current = { pos, squares: [...kept, sq].slice(-2) };
    };
    const onSquareClick = (sq: Square, fromKeyboard: boolean) => {
        const wasClaimed = !fromKeyboard && claimed.current === sq;
        claimed.current = null;
        if (wasClaimed) return;
        if (!interactive) {
            if (waiting) keep(sq);
            return;
        }
        tap(sq);
    };

    // Taps made while waiting for the legal moves, replayed once they're in:
    // a piece selects it, then one of its targets plays the move.
    useEffect(() => {
        const kept = early.current;
        if (!interactive || !kept) return;
        early.current = null;
        if (kept.pos !== pos) return;
        let sel: Square | null = null;
        for (const sq of kept.squares) {
            const moves = sel ? targetsFrom(legalMoves, sel).get(sq) : undefined;
            if (moves) return play(moves);
            sel = movable.has(sq) && sq !== sel ? sq : null;
        }
        if (sel) setSelection({ pos, square: sel });
        // Runs when the legal moves arrive (interactive turns true), not on every render.
        // eslint-disable-next-line react-hooks/exhaustive-deps
    }, [interactive, pos, legalMoves]);

    // Keyboard: the board is one Tab stop (roving tabindex). Arrow keys move
    // the focus square in screen directions; Enter or Space on a square
    // acts like a tap; Escape clears the selection.
    const [focusSquare, setFocusSquare] = useState<Square | null>(null);
    const tabStop = focusSquare ?? selected ?? [...movable][0] ?? squareAt(7, 0, orientation);
    const ARROWS: Record<string, [number, number]> = { ArrowUp: [-1, 0], ArrowDown: [1, 0], ArrowLeft: [0, -1], ArrowRight: [0, 1] };
    const onKeyDown = (e: ReactKeyboardEvent<HTMLDivElement>) => {
        const sq = (e.target as HTMLElement).closest<HTMLElement>("[data-square]")?.dataset.square;
        if (!sq) return;
        const step = ARROWS[e.key];
        if (step) {
            e.preventDefault();
            const { row, col } = screenOf(sq, orientation);
            const next = squareAt(Math.min(7, Math.max(0, row + step[0])), Math.min(7, Math.max(0, col + step[1])), orientation);
            setFocusSquare(next);
            boardRef.current?.querySelector<HTMLElement>(`[data-square="${next}"]`)?.focus();
        } else if (e.key === "Escape") {
            setSelection(null);
        }
    };

    // What a screen reader hears for a square.
    const labelOf = (sq: Square): string => {
        const code = pieces.get(sq);
        const parts = [sq, code ? pieceName(pieceOf(code)) : "empty"];
        if (sq === selected) parts.push("selected");
        if (targets.has(sq)) parts.push(code ? "capture" : "legal move");
        if (sq === lastFrom || sq === lastTo) parts.push("last move");
        if (sq === checkSquare) parts.push("in check");
        return parts.join(", ");
    };

    // Announced after each move (a polite live region).
    const lastPiece = lastTo ? pieces.get(lastTo) : undefined;
    const announcement =
        lastMove && lastPiece
            ? `${pieceName(pieceOf(lastPiece))} ${lastFrom} to ${lastTo}${lastMove.length === 5 ? " promoted" : ""}${check ? ", check" : ""}`
            : "";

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
                sq === dragging ? styles.dragOrigin : "",
            ];
            squares.push(
                <button
                    type="button"
                    key={sq}
                    className={cls.filter(Boolean).join(" ")}
                    data-square={sq}
                    tabIndex={sq === tabStop ? 0 : -1}
                    aria-label={labelOf(sq)}
                    aria-pressed={sq === selected}
                    onFocus={() => setFocusSquare(sq)}
                    onClick={(e) => onSquareClick(sq, e.detail === 0)}
                >
                    {code && <PieceView piece={pieceOf(code)} />}
                </button>,
            );
        }
    }

    // Coordinates sit in their own hidden layer, not inside the square
    // buttons: a square's name ("a8, black rook") already says where it is,
    // and a stray "8" in the button's text didn't match that name (axe,
    // label-content-name-mismatch).
    const coords = (
        <div className={styles.coords} aria-hidden="true">
            {Array.from({ length: 8 }, (_, i) => {
                const fileSq = squareAt(7, i, orientation);
                const rankSq = squareAt(i, 0, orientation);
                return [
                    <span key={`f${i}`} className={`${styles.coordCell} ${isLight(fileSq) ? styles.onLight : styles.onDark}`} style={{ left: `${i * 12.5}%`, top: "87.5%" }}>
                        <span className={styles.file}>{FILES[orientation === "white" ? i : 7 - i]}</span>
                    </span>,
                    <span key={`r${i}`} className={`${styles.coordCell} ${isLight(rankSq) ? styles.onLight : styles.onDark}`} style={{ left: 0, top: `${i * 12.5}%` }}>
                        <span className={styles.rank}>{orientation === "white" ? 8 - i : i + 1}</span>
                    </span>,
                ];
            })}
        </div>
    );

    const draggedCode = dragging ? pieces.get(dragging) : undefined;
    return (
        <div
            ref={boardRef}
            className={styles.board}
            data-orientation={orientation}
            role="group"
            aria-label={`Chess board, ${orientation} at the bottom`}
            onKeyDown={onKeyDown}
            onPointerDown={onPointerDown}
            onPointerMove={onPointerMove}
            onPointerUp={onPointerUp}
            onPointerCancel={onPointerCancel}
        >
            {squares}
            {coords}
            {arrow && <Arrow uci={arrow} orientation={orientation} />}
            <div className={styles.visuallyHidden} aria-live="polite" data-testid="announcer">
                {announcement}
            </div>
            {draggedCode && (
                <div ref={ghostRef} className={styles.ghost} data-testid="drag-ghost">
                    <PieceView piece={pieceOf(draggedCode)} />
                </div>
            )}
            {promoting && (
                <PromotionPicker
                    moves={promoting}
                    color={sideToMoveOf(fen)}
                    onPick={(m) => {
                        setPromotion(null);
                        onMove(m);
                    }}
                    onCancel={() => setPromotion(null)}
                />
            )}
        </div>
    );
}

/** An arrow from one square's centre to another's (design canvas: Ply's best move in Analysis). */
function Arrow({ uci, orientation }: { uci: string; orientation: Side }) {
    const a = screenOf(uci.slice(0, 2), orientation);
    const b = screenOf(uci.slice(2, 4), orientation);
    const [x1, y1, x2, y2] = [a.col * 100 + 50, a.row * 100 + 50, b.col * 100 + 50, b.row * 100 + 50];
    const len = Math.hypot(x2 - x1, y2 - y1) || 1;
    const [ux, uy] = [(x2 - x1) / len, (y2 - y1) / len];
    const head = 34;
    const [bx, by] = [x2 - ux * head, y2 - uy * head];
    const [px, py] = [-uy * 20, ux * 20];
    return (
        <svg className={styles.arrow} viewBox="0 0 800 800" aria-hidden="true" data-testid="best-move-arrow" data-move={uci}>
            <path d={`M${x1} ${y1}L${bx.toFixed(1)} ${by.toFixed(1)}`} strokeWidth={18} strokeLinecap="round" fill="none" />
            <path d={`M${x2} ${y2}L${(bx + px).toFixed(1)} ${(by + py).toFixed(1)}L${(bx - px).toFixed(1)} ${(by - py).toFixed(1)}Z`} strokeWidth={4} strokeLinejoin="round" />
        </svg>
    );
}
