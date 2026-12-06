"use client";

import { useEffect, useReducer, useRef, useState, useSyncExternalStore } from "react";
import {
    canUndo,
    displayFen,
    engineToMove,
    gameReducer,
    humanToMove,
    newGame,
    other,
    outcome,
    positionCommand,
    sideToMove,
    type GameState,
    type Outcome,
    type Side,
} from "@/lib/game";
import { createPlyEngine, type PlyEngine } from "@/lib/ply-engine";
import Board from "./Board";
import styles from "./Play.module.css";

const MOVE_TIMES = [500, 1000, 2000, 5000];
const noSubscribe = () => () => {};

const REASONS: Record<Outcome["reason"], string> = {
    checkmate: "checkmate",
    stalemate: "stalemate",
    insufficient: "insufficient material",
    repetition: "threefold repetition",
    fifty: "the 50-move rule",
    resignation: "resignation",
};

function statusText(g: GameState, o: Outcome | null): string {
    if (o) {
        if (!o.winner) return `Draw by ${REASONS[o.reason]}.`;
        const who = o.winner === g.humanSide ? "You win" : "Ply wins";
        return `${who} by ${REASONS[o.reason]} (${o.result}).`;
    }
    if (sideToMove(g) === g.humanSide) return g.legal?.check ? "Your move: you are in check." : "Your move.";
    return "Ply is thinking…";
}

/**
 * The play page: a game against Ply, which runs in a Web Worker on this
 * device. Rules come from the engine (legalmoves) after every move.
 */
export default function Play({ createEngine = createPlyEngine }: { createEngine?: () => PlyEngine }) {
    const [game, dispatch] = useReducer(gameReducer, undefined, () => newGame("white"));
    const [engine, setEngine] = useState<PlyEngine | null>(null);
    const [error, setError] = useState<string | null>(null);
    const [moveTimeMs, setMoveTimeMs] = useState(1000);
    const [nextSide, setNextSide] = useState<Side | "random">("white");
    const [flipped, setFlipped] = useState(false);
    // Timings shown under the board (Phase 3 predictions: load, legalmoves).
    const [timing, setTiming] = useState<{ loadMs?: number; legalMs?: number }>({});
    // null while pre-rendered (static export), then the browser's value.
    const isolated = useSyncExternalStore(noSubscribe, () => self.crossOriginIsolated, () => null);

    // Start the engine once the page is known to be cross-origin isolated.
    useEffect(() => {
        if (!isolated) return;
        const ply = createEngine();
        const t0 = performance.now();
        ply.init()
            .then(() => {
                setTiming((t) => ({ ...t, loadMs: Math.round(performance.now() - t0) }));
                setEngine(ply);
            })
            .catch((e: Error) => setError(e.message));
        return () => ply.quit();
    }, [createEngine, isolated]);

    // After every move (and on new game or undo), ask the engine for the
    // legal moves and status of the new position. A search still running
    // (undo or new game while Ply thinks) is stopped first; its bestmove
    // is dropped by the reducer (older epoch).
    const asked = useRef("");
    useEffect(() => {
        if (!engine || game.legal) return;
        const key = `${game.epoch}:${game.moves.length}`;
        if (asked.current === key) return;
        asked.current = key;
        if (engine.searching) engine.stop();
        engine.send(positionCommand(game));
        const { epoch } = game;
        const ply = game.moves.length;
        const t0 = performance.now();
        engine
            .legalMoves()
            .then((legal) => {
                setTiming((t) => ({ ...t, legalMs: Math.round((performance.now() - t0) * 10) / 10 }));
                dispatch({ type: "legal", epoch, ply, legal });
            })
            .catch((e: Error) => {
                if (engine.error) setError(e.message);  // else closed on unmount
            });
    }, [engine, game]);

    // Ply's turn: search the position the engine already has (the
    // legalmoves request above set it), then play the bestmove.
    const searched = useRef("");
    useEffect(() => {
        if (!engine || !engineToMove(game)) return;
        const key = `${game.epoch}:${game.moves.length}`;
        if (searched.current === key) return;
        searched.current = key;
        const { epoch } = game;
        const ply = game.moves.length;
        engine
            .go(`movetime ${moveTimeMs}`)
            .then((bm) => dispatch({ type: "move", uci: bm.move, epoch, ply }))
            .catch((e: Error) => {
                if (engine.error) setError(e.message);  // else closed on unmount
            });
    }, [engine, game, moveTimeMs]);

    const o = outcome(game);
    const orientation = flipped ? other(game.humanSide) : game.humanSide;
    const start = () => {
        const side = nextSide === "random" ? (Math.random() < 0.5 ? "white" : "black") : nextSide;
        setFlipped(false);
        dispatch({ type: "newGame", humanSide: side });
    };

    let status: string;
    if (error) status = `Engine error: ${error}`;
    else if (isolated === false) status = "This page isn't cross-origin isolated, so the engine can't start.";
    else if (!engine) status = "Loading Ply…";
    else status = statusText(game, o);

    return (
        <main className={styles.page}>
            <header className={styles.header}>
                <h1 className={styles.title}>Ply</h1>
                <p className={`${styles.status} ${o ? styles.over : ""} ${error ? styles.error : ""}`} role="status" aria-live="polite">
                    {status}
                </p>
            </header>

            <Board
                fen={displayFen(game)}
                legalMoves={engine && humanToMove(game) ? game.legal!.moves : []}
                orientation={orientation}
                interactive={!!engine && humanToMove(game)}
                lastMove={game.moves.at(-1) ?? null}
                check={game.legal?.check ?? false}
                onMove={(uci) => dispatch({ type: "move", uci })}
            />

            <div className={styles.controls}>
                <button type="button" onClick={() => dispatch({ type: "undo" })} disabled={!engine || !canUndo(game)}>
                    Undo
                </button>
                <button type="button" onClick={() => dispatch({ type: "resign" })} disabled={!engine || o !== null}>
                    Resign
                </button>
                <button type="button" onClick={() => setFlipped((f) => !f)}>
                    Flip board
                </button>
            </div>

            <fieldset className={styles.newGame}>
                <legend>New game</legend>
                <label>
                    You play{" "}
                    <select value={nextSide} onChange={(e) => setNextSide(e.target.value as Side | "random")}>
                        <option value="white">White</option>
                        <option value="black">Black</option>
                        <option value="random">Random</option>
                    </select>
                </label>
                <label>
                    Ply thinks{" "}
                    <select value={moveTimeMs} onChange={(e) => setMoveTimeMs(Number(e.target.value))}>
                        {MOVE_TIMES.map((ms) => (
                            <option key={ms} value={ms}>
                                {ms / 1000} s per move
                            </option>
                        ))}
                    </select>
                </label>
                <button type="button" onClick={start} disabled={!engine}>
                    Start
                </button>
            </fieldset>

            <p className={styles.timing}>
                {timing.loadMs !== undefined && `Engine loaded in ${timing.loadMs} ms`}
                {timing.legalMs !== undefined && ` · legal moves in ${timing.legalMs} ms`}
            </p>
        </main>
    );
}
