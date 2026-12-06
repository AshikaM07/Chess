// Chess clocks for a clock game (DESIGN.md, Weeks 6-7: built last). Pure:
// every function takes the current time, so tests use any clock. Times
// come from performance.now() deltas, never from counting timer ticks.
import type { Side } from "./game";

export interface TimeControl {
    baseMs: number;
    incMs: number;
}

export const TIME_CONTROLS: { id: string; label: string; tc: TimeControl }[] = [
    { id: "3+2", label: "3 + 2", tc: { baseMs: 180_000, incMs: 2_000 } },
    { id: "5+3", label: "5 + 3", tc: { baseMs: 300_000, incMs: 3_000 } },
    { id: "10+5", label: "10 + 5", tc: { baseMs: 600_000, incMs: 5_000 } },
];

export interface Clock {
    tc: TimeControl;
    /** Time left at the last switch. */
    white: number;
    black: number;
    /** Whose clock runs, and since when; null before the first move's clock starts and after the game. */
    running: Side | null;
    since: number;
}

export const newClock = (tc: TimeControl): Clock => ({ tc, white: tc.baseMs, black: tc.baseMs, running: null, since: 0 });

/** Time left for `side` at `now`. */
export function remaining(c: Clock, side: Side, now: number): number {
    const base = c[side];
    return c.running === side ? base - (now - c.since) : base;
}

/** Starts `side`'s clock (the game's first move to make). */
export const startClock = (c: Clock, side: Side, now: number): Clock => ({ ...c, running: side, since: now });

/**
 * The running side has moved: its time is charged, the increment added,
 * and the other clock starts. A move made after the flag fell doesn't count
 * (the caller checks flagged() first).
 */
export function press(c: Clock, now: number): Clock {
    if (!c.running) return c;
    const mover = c.running;
    const left = remaining(c, mover, now) + c.tc.incMs;
    return { ...c, [mover]: left, running: mover === "white" ? "black" : "white", since: now };
}

/** Stops both clocks (game over), keeping what was left. */
export function stopClock(c: Clock, now: number): Clock {
    if (!c.running) return c;
    return { ...c, [c.running]: Math.max(0, remaining(c, c.running, now)), running: null };
}

/** The side whose time has run out, if any. */
export const flagged = (c: Clock, now: number): Side | null => (c.running && remaining(c, c.running, now) <= 0 ? c.running : null);

/** "4:59", "0:09.4" under ten seconds, "0:00". */
export function clockText(ms: number): string {
    const t = Math.max(0, ms);
    if (t < 10_000) return `0:0${(Math.floor(t / 100) / 10).toFixed(1)}`;
    const s = Math.ceil(t / 1000);
    return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
}

/**
 * Ply's "go" for a clock game. At full strength the engine manages its own
 * time from wtime/btime/winc/binc. With a depth cap the engine ignores the
 * clock (it times depth searches by depth alone), so the move gets a budget
 * here: remaining/30 + 3/4 of the increment, at least 100 ms, at most half
 * of what is left.
 */
export function clockGoParams(c: Clock, mover: Side, now: number, depthCap: number | null): string {
    const w = Math.max(1, Math.round(remaining(c, "white", now)));
    const b = Math.max(1, Math.round(remaining(c, "black", now)));
    if (depthCap === null) return `wtime ${w} btime ${b} winc ${c.tc.incMs} binc ${c.tc.incMs}`;
    const left = mover === "white" ? w : b;
    const budget = Math.round(Math.min(left / 2, Math.max(100, left / 30 + (c.tc.incMs * 3) / 4)));
    return `depth ${depthCap} movetime ${budget}`;
}
