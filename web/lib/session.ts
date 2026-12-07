// The game in progress, kept on the device so it survives leaving Play
// (Home's "Continue game", a reload), and Home's request for a new game.
// Both live in the store's kv (IndexedDB).
import type { Clock } from "./clock";
import { outcome, sideToMove, type GameState, type Side } from "./game";
import type { GameSettings } from "./strength";
import { kvDelete, kvGet, kvSet } from "./store";

export interface CurrentGame {
    game: GameState;
    settings: GameSettings;
    /** ms since 1970: when the game began (PGN Date). */
    startedAt: number;
    /** A clock game's clocks, stopped (time left for each side). */
    clock: Clock | null;
    /** Once the game has ended and is in Saved games: its id there. */
    savedId?: string;
}

export interface NewGameRequest {
    side: Side | "random";
    settings: GameSettings;
}

const CURRENT = "currentGame";
const REQUEST = "newGameRequest";

/** Keeps the game in progress. A running clock is saved stopped, with the time each side had left. */
export function saveCurrent(c: CurrentGame, now: number): Promise<void> {
    const clock = c.clock?.running
        ? { ...c.clock, [c.clock.running]: Math.max(0, c.clock[c.clock.running] - (now - c.clock.since)), running: null }
        : c.clock;
    return kvSet(CURRENT, { ...c, clock });
}

export const loadCurrent = (): Promise<CurrentGame | undefined> => kvGet<CurrentGame>(CURRENT);
export const clearCurrent = (): Promise<void> => kvDelete(CURRENT);

/** True while a saved game can be continued (it has a move and hasn't ended). */
export const canContinue = (c: CurrentGame | undefined): c is CurrentGame => !!c && c.game.moves.length > 0 && outcome(c.game) === null;

/** "You play White · move 13 · your turn" */
export function continueText(c: CurrentGame): string {
    const g = c.game;
    const turn = sideToMove(g) === g.humanSide ? "your turn" : "Ply to move";
    return `You play ${g.humanSide === "white" ? "White" : "Black"} · move ${Math.floor(g.moves.length / 2) + 1} · ${turn}`;
}

/** Home asks Play for a new game; Play takes the request when it opens. */
export const requestNewGame = (r: NewGameRequest): Promise<void> => kvSet(REQUEST, r);
export async function takeNewGameRequest(): Promise<NewGameRequest | undefined> {
    const r = await kvGet<NewGameRequest>(REQUEST);
    if (r) await kvDelete(REQUEST);
    return r;
}
