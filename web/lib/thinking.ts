// The thinking panel's model (DESIGN.md, Weeks 6-7): the current search,
// folded from the engine's "info" lines. Pure functions, so the panel,
// the eval bar and the depth graph all read one value.
import type { Side } from "./game";
import type { Info, Score } from "./ply-engine";

/** One point of the depth graph: when a depth was first reached. */
export interface DepthPoint {
    timeMs: number;
    depth: number;
}

export interface SearchView {
    /** Who was to move when the search started: the engine's scores are from their side. */
    mover: Side;
    depth: number;
    seldepth: number;
    /** From White's point of view. */
    score: Score | null;
    bound: "lower" | "upper" | null;
    nodes: number;
    nps: number;
    timeMs: number;
    /** Principal variation, UCI. */
    pv: string[];
    graph: DepthPoint[];
}

export const emptySearch = (mover: Side): SearchView => ({
    mover,
    depth: 0,
    seldepth: 0,
    score: null,
    bound: null,
    nodes: 0,
    nps: 0,
    timeMs: 0,
    pv: [],
    graph: [],
});

/** Folds one parsed info line into the view. "info string" and empty lines change nothing. */
export function addInfo(v: SearchView, info: Info): SearchView {
    if (info.depth === undefined) return v;
    const next: SearchView = { ...v };
    if (info.depth > v.depth) next.graph = [...v.graph, { timeMs: info.timeMs ?? v.timeMs, depth: info.depth }];
    next.depth = Math.max(v.depth, info.depth);
    if (info.seldepth !== undefined) next.seldepth = info.seldepth;
    if (info.nodes !== undefined) next.nodes = info.nodes;
    if (info.nps !== undefined) next.nps = info.nps;
    else if (info.nodes !== undefined && info.timeMs) next.nps = Math.round((info.nodes * 1000) / info.timeMs);
    if (info.timeMs !== undefined) next.timeMs = info.timeMs;
    if (info.score) {
        // The engine reports from the mover's side; the panel shows White's.
        const sign = v.mover === "white" ? 1 : -1;
        next.score = { kind: info.score.kind, value: info.score.value * sign };
        next.bound = info.bound ?? null;
    }
    if (info.pv?.length) next.pv = info.pv;
    return next;
}

/** "+0.48", "-1.20", "0.00", "#3" (White mates), "#-3" (Black mates). */
export function scoreText(s: Score | null): string {
    if (!s) return "…";
    if (s.kind === "mate") return `#${s.value}`;
    if (s.value === 0) return "0.00";
    return `${s.value > 0 ? "+" : "-"}${(Math.abs(s.value) / 100).toFixed(2)}`;
}

/** A short reading of the score, from White's point of view. */
export function scoreNote(s: Score | null): string {
    if (!s) return "";
    if (s.kind === "mate") {
        const who = s.value > 0 ? "White" : "Black";
        return `${who} mates in ${Math.abs(s.value)}`;
    }
    const a = Math.abs(s.value);
    const who = s.value > 0 ? "White" : "Black";
    if (a < 30) return "The position is equal";
    if (a < 100) return `${who} is slightly better`;
    if (a < 300) return `${who} is better`;
    return `${who} is winning`;
}

/**
 * The eval bar's white share, 0..1: a logistic curve of the pawn score
 * (the design's 1 / (1 + e^(-0.55 * pawns))), kept between 3% and 97%; a
 * mate fills the bar completely for the side that mates.
 */
export function whiteShare(s: Score | null): number {
    if (!s) return 0.5;
    if (s.kind === "mate") return s.value > 0 ? 1 : 0;
    const f = 1 / (1 + Math.exp(-0.55 * (s.value / 100)));
    return Math.min(0.97, Math.max(0.03, f));
}

/** "1.42 Mn/s", "820 kn/s". */
export function speedText(nps: number): string {
    if (!nps) return "—";
    return nps >= 1e6 ? `${(nps / 1e6).toFixed(2)} Mn/s` : `${Math.round(nps / 1000)} kn/s`;
}

/** "9.8M", "312k", "950". */
export function countText(n: number): string {
    if (n >= 1e6) return `${(n / 1e6).toFixed(1)}M`;
    if (n >= 1e3) return `${Math.round(n / 1e3)}k`;
    return String(n);
}

/**
 * Numbers a SAN line for display: ["Nf3","Nc6"] from move 13 with White
 * to move -> ["13.", "Nf3", "Nc6"]; with Black to move -> ["13…", "Nf3",
 * "14.", "Nc6"].
 */
export function numberLine(san: readonly string[], fullmove: number, mover: Side): string[] {
    const out: string[] = [];
    let n = fullmove;
    let white = mover === "white";
    san.forEach((m, i) => {
        if (white) out.push(`${n}.`);
        else if (i === 0) out.push(`${n}…`);
        out.push(m);
        if (!white) n++;
        white = !white;
    });
    return out;
}

/**
 * Calls `render` at most once per animation frame and at most once every
 * `minMs` (default 100 ms: no more than 10 renders a second), however
 * often `poke` is called. `schedule` and `now` are injectable for tests.
 */
export function createThrottle(
    render: () => void,
    minMs = 100,
    schedule: (cb: () => void) => unknown = (cb) => requestAnimationFrame(() => cb()),
    now: () => number = () => performance.now(),
) {
    let pending = false;
    let last = -Infinity;
    let stopped = false;
    const run = () => {
        if (stopped) return;
        const t = now();
        if (t - last < minMs) {
            schedule(run);  // too soon: look again next frame
            return;
        }
        pending = false;
        last = t;
        render();
    };
    return {
        poke() {
            if (pending || stopped) return;
            pending = true;
            schedule(run);
        },
        stop() {
            stopped = true;
        },
    };
}
