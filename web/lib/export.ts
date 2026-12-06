// A game as PGN, and getting it off the device (DESIGN.md, Weeks 8-9).
import { displayFen, outcome, type GameState } from "./game";
import { newGameId, type SavedGame } from "./store";
import { writePgn } from "./pgn";
import { strengthLabel, type GameSettings } from "./strength";

const TERMINATION: Record<string, string> = {
    checkmate: "normal",
    stalemate: "normal",
    insufficient: "normal",
    repetition: "normal",
    fifty: "normal",
    resignation: "normal",
    timeout: "time forfeit",
};

/** "2026.12.06" */
export const pgnDate = (d: Date): string =>
    `${d.getFullYear()}.${String(d.getMonth() + 1).padStart(2, "0")}.${String(d.getDate()).padStart(2, "0")}`;

/** True once every move's SAN has come back from the engine. */
export const canExport = (g: GameState): boolean => g.san.length === g.moves.length && g.moves.every((_, i) => !!g.san[i]);

/** The game as PGN text: seven-tag roster, then TimeControl, Termination and PlyCount. */
export function gamePgn(g: GameState, s: GameSettings, date: Date): string {
    const o = outcome(g);
    const ply = `Ply (${strengthLabel(s.strength)})`;
    const tags: [string, string][] = [
        ["Event", "Casual game"],
        ["Site", "Ply"],
        ["Date", pgnDate(date)],
        ["Round", "-"],
        ["White", g.humanSide === "white" ? "You" : ply],
        ["Black", g.humanSide === "black" ? "You" : ply],
    ];
    if (s.clock) {
        const [base, inc] = s.clock.split("+").map(Number);
        tags.push(["TimeControl", `${(base ?? 0) * 60}+${inc ?? 0}`]);
    }
    if (o) tags.push(["Termination", TERMINATION[o.reason] ?? "normal"]);
    tags.push(["PlyCount", String(g.moves.length)]);
    return writePgn({ tags, san: g.san, result: o?.result ?? "*" });
}

/** "ply-2026-12-06-1915.pgn" */
export function pgnFileName(date: Date): string {
    const p = (n: number) => String(n).padStart(2, "0");
    return `ply-${date.getFullYear()}-${p(date.getMonth() + 1)}-${p(date.getDate())}-${p(date.getHours())}${p(date.getMinutes())}.pgn`;
}

/** Saves `text` as a file through the browser's download. */
export function downloadText(text: string, fileName: string, type = "application/x-chess-pgn"): void {
    const url = URL.createObjectURL(new Blob([text], { type }));
    const a = document.createElement("a");
    a.href = url;
    a.download = fileName;
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
}

/** Copies `text`; false where the clipboard isn't available (insecure origin, permission). */
export async function copyText(text: string): Promise<boolean> {
    try {
        await navigator.clipboard.writeText(text);
        return true;
    } catch {
        return false;
    }
}

/** A finished game as a saved-games record (lib/store); null while it's still going or its SAN isn't all back. */
export function savedRecord(g: GameState, s: GameSettings, startedAt: Date, now = Date.now()): SavedGame | null {
    const o = outcome(g);
    if (!o || !canExport(g)) return null;
    return {
        id: newGameId(now),
        savedAt: now,
        pgn: gamePgn(g, s, startedAt),
        result: o.result,
        reason: o.reason,
        yours: o.winner === null ? "draw" : o.winner === g.humanSide ? "win" : "loss",
        humanSide: g.humanSide,
        strength: strengthLabel(s.strength),
        clock: s.clock,
        plies: g.moves.length,
        finalFen: displayFen(g),
    };
}
