"use client";

import { useEffect, useState } from "react";
import type { Side } from "@/lib/game";
import { clockText, remaining, type Clock } from "@/lib/clock";
import styles from "./PlayerBar.module.css";

/**
 * One player's clock. Only this component re-renders while its clock runs
 * (every 100 ms); the time shown is computed from performance.now(), not
 * counted from ticks.
 */
export default function ClockText({ clock, side }: { clock: Clock; side: Side }) {
    const running = clock.running === side;
    const [now, setNow] = useState<number | null>(null);
    useEffect(() => {
        if (!running) return;
        const first = setTimeout(() => setNow(performance.now()), 0);
        const tick = setInterval(() => setNow(performance.now()), 100);
        return () => {
            clearTimeout(first);
            clearInterval(tick);
        };
    }, [running]);
    const ms = running && now !== null ? remaining(clock, side, Math.max(now, clock.since)) : clock[side];
    const cls = [styles.clock, running ? styles.clockRunning : "", ms < 20_000 ? styles.clockLow : ""].filter(Boolean).join(" ");
    return (
        <span className={cls} role="timer" aria-label={`${side === "white" ? "White" : "Black"} clock`} data-testid={`clock-${side}`}>
            {clockText(ms)}
        </span>
    );
}
