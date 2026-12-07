"use client";

import { useEffect, useRef } from "react";
import styles from "./WhyDialog.module.css";
import ui from "./ui.module.css";

/**
 * "Why?" (design canvas, Play): Ply explaining a move is not built yet, so
 * this says what it will do and that it is coming, with the canvas's
 * placeholder lines. Nothing pretends to explain anything.
 */
export default function WhyDialog({ wide, onClose }: { wide: boolean; onClose: () => void }) {
    const okRef = useRef<HTMLButtonElement>(null);
    useEffect(() => okRef.current?.focus(), []);
    return (
        <div className={`${styles.backdrop} ${wide ? styles.wide : ""}`} onClick={onClose} onKeyDown={(e) => e.key === "Escape" && onClose()}>
            <div role="dialog" aria-modal="true" aria-labelledby="why-title" className={styles.dialog} onClick={(e) => e.stopPropagation()}>
                <div className={styles.head}>
                    <h2 id="why-title" className={styles.title}>
                        Why?
                    </h2>
                    <span className={ui.soon}>Coming soon</span>
                </div>
                <p className={styles.text}>
                    {wide
                        ? "Tap Why? on any move and Ply will explain it in plain words: the threat it creates, the plan it supports and what it gives up. The explanation will sit right here, next to the board."
                        : "Ply will explain the idea behind a move in plain words: the threat it creates, the plan it supports and what it gives up."}
                </p>
                <div className={styles.lines} aria-hidden="true">
                    <div style={{ width: "92%" }} />
                    <div style={{ width: "78%" }} />
                    <div style={{ width: "56%" }} />
                </div>
                <button ref={okRef} type="button" className={styles.ok} onClick={onClose}>
                    Got it
                </button>
            </div>
        </div>
    );
}
