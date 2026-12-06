"use client";

import type { KeyboardEvent, ReactNode } from "react";
import styles from "./ui.module.css";

/**
 * The design canvas's segmented choice: a radio group of pill buttons.
 * Arrow keys move the choice, as in any radio group.
 */
export default function Segmented<T extends string>({
    label,
    value,
    options,
    onChange,
}: {
    label: string;
    value: T;
    options: { value: T; label: ReactNode; disabled?: boolean }[];
    onChange: (v: T) => void;
}) {
    const enabled = options.filter((o) => !o.disabled);
    const onKey = (e: KeyboardEvent<HTMLDivElement>) => {
        const step = e.key === "ArrowRight" || e.key === "ArrowDown" ? 1 : e.key === "ArrowLeft" || e.key === "ArrowUp" ? -1 : 0;
        if (!step) return;
        e.preventDefault();
        const i = enabled.findIndex((o) => o.value === value);
        const next = enabled[(i + step + enabled.length) % enabled.length]!;
        onChange(next.value);
        (e.currentTarget.querySelector(`[data-value="${next.value}"]`) as HTMLElement | null)?.focus();
    };
    return (
        <div role="radiogroup" aria-label={label} className={styles.segments} onKeyDown={onKey}>
            {options.map((o) => (
                <button
                    key={o.value}
                    type="button"
                    role="radio"
                    aria-checked={o.value === value}
                    tabIndex={o.value === value ? 0 : -1}
                    disabled={o.disabled}
                    data-value={o.value}
                    className={styles.segment}
                    onClick={() => onChange(o.value)}
                >
                    {o.label}
                </button>
            ))}
        </div>
    );
}
