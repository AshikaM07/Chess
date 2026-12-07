"use client";

import { useEffect, useRef, useState, type RefObject } from "react";
import { humanToMove, outcome, type GameState } from "@/lib/game";
import type { Strength } from "@/lib/strength";
import { seeded, stats, type LegalSample, type Stats } from "@/lib/timing";
import styles from "./TimingCheck.module.css";

/**
 * The hidden legal-moves timing check (/play/?timing; DESIGN.md, Weeks
 * 10-11). It plays on the real Play page, through the same code as a tap,
 * and times Play's legal-moves request in three situations, 200 times each:
 *   1. after a move (yours or Ply's on Easy): nothing else going on;
 *   2. straight after Undo (Play re-renders the page at the same time);
 *   3. Undo while Ply is still searching (Max): the search must stop first.
 * Moves are random but seeded, so every run plays the same ones.
 */
const PER_PHASE = 200;
const PHASES = ["after a move", "after Undo", "Undo while Ply searches"] as const;
type Phase = (typeof PHASES)[number];

interface Props {
    probe: RefObject<((s: LegalSample) => void) | null>;
    game: GameState;
    searching: () => boolean;
    move: (uci: string) => void;
    undo: () => void;
    newGame: (strength: Strength, moveTimeMs: number) => void;
    setStrength: (strength: Strength, moveTimeMs: number) => void;
}

interface Row {
    phase: Phase;
    rt: Stats;
    engine: Stats;
    position: Stats;
    inMs: Stats;
    busy: Stats;
    busyWith: string;
    back: Stats;
}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));
const f = (x: number) => (Number.isFinite(x) ? x.toFixed(1) : "–");

export default function TimingCheck(p: Props) {
    const [state, setState] = useState<"idle" | "running" | "done" | "failed">("idle");
    const [progress, setProgress] = useState("");
    const [rows, setRows] = useState<Row[]>([]);
    const [copied, setCopied] = useState(false);
    const gameRef = useRef(p.game);
    const props = useRef(p);
    useEffect(() => {
        gameRef.current = p.game;
        props.current = p;
    });

    async function run() {
        setState("running");
        setRows([]);
        const rng = seeded(20261207);
        const { probe } = props.current;
        // Every legal-moves reply in order; a step waits for the next index, so
        // a reply that comes quickly (Ply on Easy) is never missed.
        const samples: LegalSample[] = [];
        probe.current = (s) => void samples.push(s);
        const until = async (test: () => boolean, what: string, timeoutMs = 20000) => {
            const end = performance.now() + timeoutMs;
            while (!test()) {
                if (performance.now() > end) throw new Error(`timed out waiting for ${what}`);
                await sleep(10);
            }
        };
        /** The reply at index n (waiting for it). */
        const next = async (n: number) => {
            await until(() => samples.length > n, "a legal-moves reply");
            return samples[n]!;
        };
        /** Runs `action` and returns the reply it causes. */
        const sampleOf = (action: () => void) => {
            const n = samples.length;
            action();
            return next(n);
        };
        const g = () => gameRef.current;
        const yourTurn = () => !!g().legal && humanToMove(g()) && !outcome(g());
        const randomMove = () => {
            const moves = g().legal!.moves;
            return moves[Math.floor(rng() * moves.length)]!;
        };
        const fresh = async () => {
            props.current.newGame("easy", 500);
            await until(yourTurn, "a new game");
        };
        /** Your random move, then Ply's reply (a new game when one ends). */
        const pair = async (keep: LegalSample[] | null) => {
            await until(() => yourTurn() || !!outcome(g()), "your turn");
            if (outcome(g())) return fresh();
            const n = samples.length;
            props.current.move(randomMove());
            keep?.push(await next(n));
            // Ply's reply, unless your move ended the game.
            await until(() => samples.length > n + 1 || (!!g().legal && !!outcome(g()) && g().moves.length > 0), "Ply's move");
            if (samples.length > n + 1) keep?.push(samples[n + 1]!);
            await until(() => yourTurn() || !!outcome(g()), "your turn");
            if (outcome(g())) await fresh();
        };
        const done: Row[] = [];
        const finish = (phase: Phase, xs: LegalSample[]) => {
            done.push({
                phase,
                rt: stats(xs.map((x) => x.rtMs)),
                engine: stats(xs.map((x) => x.engineMs)),
                position: stats(xs.map((x) => x.positionMs)),
                inMs: stats(xs.map((x) => x.inMs)),
                busy: stats(xs.map((x) => x.busyMs)),
                busyWith: [...new Set(xs.filter((x) => x.busyMs > 1).map((x) => x.busyWith))].join(", ") || "nothing",
                back: stats(xs.map((x) => x.backMs)),
            });
            setRows([...done]);
        };

        try {
            await fresh();
            // 1. After a move.
            const a: LegalSample[] = [];
            while (a.length < PER_PHASE) {
                await pair(a);
                setProgress(`1 of 3, after a move: ${Math.min(a.length, PER_PHASE)}/${PER_PHASE}`);
            }
            finish(PHASES[0], a.slice(0, PER_PHASE));
            // 2. After Undo: two moves each, then Undo (so the game moves on).
            const b: LegalSample[] = [];
            while (b.length < PER_PHASE) {
                await pair(null);
                await pair(null);
                await until(yourTurn, "your turn");
                if (g().moves.length < 2) continue;
                b.push(await sampleOf(() => props.current.undo()));
                await until(yourTurn, "your turn after Undo");
                setProgress(`2 of 3, after Undo: ${b.length}/${PER_PHASE}`);
            }
            finish(PHASES[1], b);
            // 3. Undo while Ply searches (Max, 3 s a move): your move, then Undo
            //    50-250 ms into Ply's search. Always from the same position.
            props.current.setStrength("max", 3000);
            const c: LegalSample[] = [];
            while (c.length < PER_PHASE) {
                await until(yourTurn, "your turn");
                await sampleOf(() => props.current.move(randomMove()));
                if (outcome(g())) {
                    await fresh();
                    props.current.setStrength("max", 3000);
                    continue;
                }
                await until(() => props.current.searching(), "Ply's search");
                await sleep(50 + rng() * 200);
                c.push(await sampleOf(() => props.current.undo()));
                setProgress(`3 of 3, Undo while Ply searches: ${c.length}/${PER_PHASE}`);
            }
            finish(PHASES[2], c);
            setState("done");
            setProgress("Done.");
        } catch (e) {
            setState("failed");
            setProgress(`Stopped: ${(e as Error).message}`);
        } finally {
            probe.current = null;
        }
    }

    const device = typeof navigator === "undefined" ? "" : `${navigator.userAgent} · ${navigator.hardwareConcurrency} cores`;
    const text = [
        `Ply legal-moves timing (/play/?timing), ${PER_PHASE} each, ms: median / 95th percentile / max`,
        `Device: ${device}`,
        ...rows.map(
            (r) =>
                `${r.phase}: round trip ${f(r.rt.median)} / ${f(r.rt.p95)} / ${f(r.rt.max)}; engine ${f(r.engine.median)} / ${f(r.engine.p95)} / ${f(r.engine.max)}` +
                ` (position ${f(r.position.median)} / ${f(r.position.max)}); to the engine ${f(r.inMs.median)} / ${f(r.inMs.max)} (of which waiting for an earlier command ${f(r.busy.median)} / ${f(r.busy.max)}: ${r.busyWith}); back to the page ${f(r.back.median)} / ${f(r.back.p95)} / ${f(r.back.max)}`,
        ),
    ].join("\n");

    return (
        <section className={styles.panel} aria-label="Timing check" data-testid="timing-check">
            <h2 className={styles.title}>Legal-moves timing</h2>
            <p className={styles.note}>
                Plays by itself on this page, then shows how long Ply took to answer with the legal moves: after a move, after Undo, and Undo while Ply searches ({PER_PHASE} each, about 2–4 minutes on a phone). Keep the screen on.
            </p>
            {state !== "running" && (
                <button type="button" className={styles.start} onClick={() => void run()}>
                    {state === "idle" ? "Start" : "Run again"}
                </button>
            )}
            <p className={styles.progress} role="status" aria-live="polite">
                {progress}
            </p>
            {rows.length > 0 && (
                <>
                    <table className={styles.table}>
                        <thead>
                            <tr>
                                <th scope="col">ms</th>
                                <th scope="col">Round trip</th>
                                <th scope="col">In the engine</th>
                                <th scope="col">Back to the page</th>
                            </tr>
                        </thead>
                        <tbody>
                            {rows.map((r) => (
                                <tr key={r.phase}>
                                    <th scope="row">{r.phase}</th>
                                    <td>
                                        {f(r.rt.median)} · {f(r.rt.p95)} · {f(r.rt.max)}
                                    </td>
                                    <td>
                                        {f(r.engine.median)} · {f(r.engine.p95)} · {f(r.engine.max)}
                                    </td>
                                    <td>
                                        {f(r.back.median)} · {f(r.back.p95)} · {f(r.back.max)}
                                    </td>
                                </tr>
                            ))}
                        </tbody>
                    </table>
                    <p className={styles.note}>Median · 95th percentile · max.</p>
                    {state === "done" && (
                        <button
                            type="button"
                            className={styles.start}
                            onClick={() =>
                                void navigator.clipboard
                                    ?.writeText(text)
                                    .then(() => setCopied(true))
                                    .catch(() => {})
                            }
                        >
                            {copied ? "Copied" : "Copy results"}
                        </button>
                    )}
                    <pre className={styles.raw} data-testid="timing-results">
                        {text}
                    </pre>
                </>
            )}
        </section>
    );
}
