"use client";

import { useEffect, useRef, useState, type PointerEvent as ReactPointerEvent, type ReactNode } from "react";
import Icon from "./Icon";
import styles from "./MovesSheet.module.css";

/** Past this many px down, a swipe on the handle closes the sheet. */
const CLOSE_SWIPE = 60;

/**
 * The whole game's moves in a sheet over the bottom half of the screen
 * (phones; the user's choice, 2026-12-08): the board stays in view above,
 * the list scrolls, a move tapped shows its position and the sheet stays
 * open. Closed by ✕, a tap above it, Escape, or a swipe down on the handle.
 */
export default function MovesSheet({ open, onClose, current, children }: { open: boolean; onClose: () => void; current: number; children: ReactNode }) {
    const closeRef = useRef<HTMLButtonElement>(null);
    const bodyRef = useRef<HTMLDivElement>(null);
    const swipe = useRef<{ id: number; y: number } | null>(null);
    const [dy, setDy] = useState(0);

    // On opening: focus ✕, Escape closes; on closing, focus goes back.
    useEffect(() => {
        if (!open) return;
        const opener = document.activeElement instanceof HTMLElement ? document.activeElement : null;
        closeRef.current?.focus();
        const onKey = (e: KeyboardEvent) => e.key === "Escape" && onClose();
        document.addEventListener("keydown", onKey);
        return () => {
            document.removeEventListener("keydown", onKey);
            setDy(0);
            opener?.focus();
        };
    }, [open, onClose]);

    // The current move in view: centred on opening, then only as far as needed.
    const opened = useRef(false);
    useEffect(() => {
        if (!open) {
            opened.current = false;
            return;
        }
        const body = bodyRef.current;
        const el = body?.querySelector<HTMLElement>('[aria-current="step"]');
        if (!body || !el) return;
        const top = el.offsetTop - body.offsetTop;
        if (!opened.current) body.scrollTop = top - (body.clientHeight - el.offsetHeight) / 2;
        else if (top < body.scrollTop) body.scrollTop = top;
        else if (top + el.offsetHeight > body.scrollTop + body.clientHeight) body.scrollTop = top + el.offsetHeight - body.clientHeight;
        opened.current = true;
    }, [open, current]);

    if (!open) return null;

    const onDown = (e: ReactPointerEvent<HTMLDivElement>) => {
        swipe.current = { id: e.pointerId, y: e.clientY };
        e.currentTarget.setPointerCapture?.(e.pointerId);
    };
    const onMove = (e: ReactPointerEvent<HTMLDivElement>) => {
        if (swipe.current?.id === e.pointerId) setDy(Math.max(0, e.clientY - swipe.current.y));
    };
    const onUp = (e: ReactPointerEvent<HTMLDivElement>) => {
        if (swipe.current?.id !== e.pointerId) return;
        const moved = e.clientY - swipe.current.y;
        swipe.current = null;
        if (moved > CLOSE_SWIPE) onClose();
        else setDy(0);
    };

    return (
        <div className={styles.backdrop} onClick={onClose} data-testid="moves-backdrop">
            <section
                role="dialog"
                aria-modal="true"
                aria-label="All moves"
                className={styles.sheet}
                style={dy ? { transform: `translateY(${dy}px)`, transition: "none" } : undefined}
                onClick={(e) => e.stopPropagation()}
            >
                <div className={styles.handleRow} onPointerDown={onDown} onPointerMove={onMove} onPointerUp={onUp} onPointerCancel={() => ((swipe.current = null), setDy(0))}>
                    <span className={styles.handle} aria-hidden="true" />
                </div>
                <div className={styles.head}>
                    <h2 className={styles.title}>Moves</h2>
                    <button ref={closeRef} type="button" className={styles.close} aria-label="Close moves" onClick={onClose}>
                        <Icon name="close" size={20} />
                    </button>
                </div>
                <div ref={bodyRef} className={styles.body}>
                    {children}
                </div>
            </section>
        </div>
    );
}

/** The button that opens the sheet, above the compact move list. */
export function AllMovesButton({ onOpen, disabled = false }: { onOpen: () => void; disabled?: boolean }) {
    return (
        <button type="button" className={styles.open} onClick={onOpen} disabled={disabled} aria-haspopup="dialog">
            All moves
            <span className={styles.up} aria-hidden="true">
                <Icon name="chevR" size={16} />
            </span>
        </button>
    );
}
