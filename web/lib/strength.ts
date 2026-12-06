// Ply's strength levels (DESIGN.md, Weeks 6-7; the design canvas's Easy /
// Medium / Hard / Max): a depth cap plus a time per move. The engine
// honours both limits together. No rating is claimed for the lower levels.
export type Strength = "easy" | "medium" | "hard" | "max";

export const STRENGTHS: { id: Strength; label: string; depth: number | null }[] = [
    { id: "easy", label: "Easy", depth: 2 },
    { id: "medium", label: "Medium", depth: 5 },
    { id: "hard", label: "Hard", depth: 9 },
    { id: "max", label: "Max", depth: null },
];

export const MOVE_TIMES_MS = [500, 1500, 5000] as const;

export interface GameSettings {
    strength: Strength;
    moveTimeMs: number;
}

export const DEFAULT_SETTINGS: GameSettings = { strength: "medium", moveTimeMs: 1500 };

/** The "go" parameters for Ply's move: "depth 5 movetime 1500", or "movetime 1500" at Max. */
export function goParams(s: GameSettings): string {
    const depth = STRENGTHS.find((x) => x.id === s.strength)?.depth ?? null;
    return depth ? `depth ${depth} movetime ${s.moveTimeMs}` : `movetime ${s.moveTimeMs}`;
}

export const strengthLabel = (s: Strength): string => STRENGTHS.find((x) => x.id === s)?.label ?? s;

/** "Medium · 1.5 s per move", as in the design's header. */
export const settingsText = (s: GameSettings): string => `${strengthLabel(s.strength)} · ${s.moveTimeMs / 1000} s per move`;
