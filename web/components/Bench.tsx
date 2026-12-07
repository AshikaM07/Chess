"use client";

import { useEffect, useRef, useState } from "react";
import { isAndroid } from "@/lib/native";
import { createPlyEngine, type PlyEngine } from "@/lib/ply-engine";
import styles from "./Bench.module.css";

/** Bench's node count: the same on every build (native, WASM, Android). */
export const BENCH_NODES = 289924;

export interface BenchRun {
    nodes: number;
    ms: number;
    nps: number;
}

/** Reads bench's summary lines ("Total time (ms) : 6726", "Nodes searched  : 289924"); null until both are seen. */
export function parseBench(lines: readonly string[]): BenchRun | null {
    const value = (label: string) => {
        const line = lines.find((l) => l.startsWith(label));
        return line === undefined ? NaN : Number(line.slice(line.indexOf(":") + 1).trim());
    };
    const nodes = value("Nodes searched");
    const ms = value("Total time (ms)");
    if (!Number.isFinite(nodes) || !Number.isFinite(ms)) return null;
    return { nodes, ms, nps: ms > 0 ? Math.round((nodes * 1000) / ms) : 0 };
}

/** The median of the runs' nodes per second (the middle one; the upper middle for an even count). */
export function medianNps(runs: readonly BenchRun[]): number {
    const sorted = runs.map((r) => r.nps).sort((a, b) => a - b);
    return sorted[Math.floor(sorted.length / 2)] ?? 0;
}

/** Runs "bench" once on `engine` and resolves with its numbers. */
export async function runBench(engine: PlyEngine, timeoutMs = 600_000): Promise<BenchRun> {
    const lines: string[] = [];
    const off = engine.onLine((l) => lines.push(l));
    try {
        await engine.waitFor(/^Nodes\/second/, timeoutMs, "bench");
        engine.send("isready");
        await engine.waitFor(/^readyok$/, 10_000, "readyok after bench");
    } finally {
        off();
    }
    const run = parseBench(lines);
    if (!run) throw new Error("bench printed no summary");
    return run;
}

const RUNS = 5;

export default function Bench({ createEngine = createPlyEngine }: { createEngine?: () => PlyEngine }) {
    const engine = useRef<PlyEngine | null>(null);
    const [ready, setReady] = useState(false);
    const [runs, setRuns] = useState<BenchRun[]>([]);
    const [running, setRunning] = useState(false);
    const [error, setError] = useState<string | null>(null);

    useEffect(() => {
        const e = createEngine();
        engine.current = e;
        e.init().then(
            () => setReady(true),
            (err: Error) => setError(err.message),
        );
        return () => e.quit();
    }, [createEngine]);

    const start = async () => {
        const e = engine.current;
        if (!e) return;
        setRuns([]);
        setRunning(true);
        setError(null);
        try {
            for (let i = 0; i < RUNS; i++) {
                const wait = runBench(e);
                e.send("bench");
                const run = await wait;
                setRuns((r) => [...r, run]);
            }
        } catch (err) {
            setError((err as Error).message);
        } finally {
            setRunning(false);
        }
    };

    const build = isAndroid() ? "Android app (native engine)" : "Web (WebAssembly engine)";
    const done = runs.length === RUNS;
    return (
        <main className={styles.page}>
            <h1 className={styles.title}>Bench</h1>
            <p className={styles.meta} data-testid="bench-build">
                {build} · {typeof navigator === "undefined" ? "" : `${navigator.hardwareConcurrency ?? "?"} cores`}
            </p>
            <button type="button" className={styles.run} disabled={!ready || running} onClick={() => void start()}>
                {running ? `Running ${runs.length + 1} of ${RUNS}…` : `Run bench ${RUNS} times`}
            </button>
            {error && <p role="alert">Error: {error}</p>}
            <table className={styles.table}>
                <thead>
                    <tr>
                        <th>Run</th>
                        <th>Nodes</th>
                        <th>ms</th>
                        <th>Nodes/s</th>
                    </tr>
                </thead>
                <tbody>
                    {runs.map((r, i) => (
                        <tr key={i} data-testid="bench-run">
                            <td>{i + 1}</td>
                            <td className={r.nodes === BENCH_NODES ? "" : styles.bad}>{r.nodes}</td>
                            <td>{r.ms}</td>
                            <td>{r.nps}</td>
                        </tr>
                    ))}
                </tbody>
            </table>
            {done && (
                <p className={styles.result} data-testid="bench-result">
                    Median {medianNps(runs)} nodes/s ·{" "}
                    {runs.every((r) => r.nodes === BENCH_NODES) ? `nodes ${BENCH_NODES} every run` : "NODE COUNT WRONG"}
                </p>
            )}
        </main>
    );
}
