"use client";

import Link from "next/link";
import { useCallback, useEffect, useRef, useState, useSyncExternalStore, type DragEvent } from "react";
import { sideToMoveOf } from "@/lib/board";
import { copyText, downloadText } from "@/lib/share";
import { other, type Side } from "@/lib/game";
import { PgnError, parsePgn, readMoves, tag, writePgn, type PgnGame } from "@/lib/pgn";
import { createPlyEngine, type PlyEngine } from "@/lib/ply-engine";
import { BLOCK_DETAIL, BLOCK_STATUS, engineBlock } from "@/lib/support";
import { useAway } from "@/lib/native-hooks";
import { getGame, listGames, type SavedGame } from "@/lib/store";
import { addInfo, createThrottle, emptySearch, numberLine, scoreText, type SearchView } from "@/lib/thinking";
import { moveLabel, prepareGame, yourSide, type ViewGame } from "@/lib/viewer";
import PageMain from "./PageMain";
import AppShell, { useWide } from "./AppShell";
import Board from "./Board";
import EngineStatus from "./EngineStatus";
import EvalBar from "./EvalBar";
import Icon from "./Icon";
import MiniBoard from "./MiniBoard";
import MoveList, { MoveNav } from "./MoveList";
import MovesSheet, { AllMovesButton } from "./MovesSheet";
import ThinkingPanel from "./ThinkingPanel";
import { holdRegistration } from "@/lib/pwa";
import styles from "./Analysis.module.css";
import ui from "./ui.module.css";

/** Ply analyses each position you view for at most this long (a phone's battery). */
export const ANALYSIS_MS = 15000;
const MAX_FILE = 5 * 1024 * 1024;
const noSubscribe = () => () => {};

type Check = { kind: "idle" } | { kind: "checking" } | { kind: "ok"; text: string } | { kind: "error"; text: string };

const gameTitle = (g: { tags: [string, string][] }) => `${tagOf(g.tags, "White") ?? "White"} vs ${tagOf(g.tags, "Black") ?? "Black"}`;
const tagOf = (tags: [string, string][], name: string) => tags.find(([n]) => n === name)?.[1];
const RESULT: Record<string, string> = { "1-0": "1–0", "0-1": "0–1", "1/2-1/2": "½–½", "*": "in progress" };

/**
 * Analyse a game (design canvas "Analysis"): import a PGN or open a saved
 * game, step through it, and see Ply's analysis of each position.
 */
export default function Analysis({ createEngine = createPlyEngine }: { createEngine?: () => PlyEngine }) {
    const wide = useWide();
    // Why the engine can't start in this browser (lib/support), null if it can; undefined in the server's HTML.
    const block = useSyncExternalStore(noSubscribe, engineBlock, () => undefined);
    const isolated = block === undefined ? null : block === null;
    const away = useAway();
    const [engine, setEngine] = useState<PlyEngine | null>(null);
    const [error, setError] = useState<string | null>(null);
    const [game, setGame] = useState<ViewGame | null>(null);
    const [gameId, setGameId] = useState(0);
    const [ply, setPly] = useState(0);
    // Phones: the whole game in a sheet over the bottom half.
    const [sheet, setSheet] = useState(false);
    const closeSheet = useCallback(() => setSheet(false), []);
    const [mode, setMode] = useState<"import" | "view">("import");
    const [orientation, setOrientation] = useState<Side>("white");

    // Import
    const [tab, setTab] = useState<"paste" | "upload">("paste");
    const [text, setText] = useState("");
    const [games, setGames] = useState<PgnGame[]>([]);
    const [choice, setChoice] = useState(0);
    const [check, setCheck] = useState<Check>({ kind: "idle" });
    const [saved, setSaved] = useState<SavedGame[]>([]);
    const [dragging, setDragging] = useState(false);

    useEffect(() => {
        if (!isolated) return;
        const ply = createEngine();
        holdRegistration(ply.init())
            .then(() => setEngine(ply))
            .catch((e: Error) => setError(e.message));
        return () => ply.quit();
    }, [createEngine, isolated]);

    // Ready (PageMain) once the engine has answered, the recent saved games
    // are read, and a saved game asked for in the address is open: Analyse
    // game does nothing without the engine.
    const [savedRead, setSavedRead] = useState(false);
    // A saved game asked for in the address (#game=<id>) is being opened.
    const [opening, setOpening] = useState(() => typeof window !== "undefined" && /#game=[\w-]+/.test(window.location.hash));
    const ready = !!engine && savedRead && !opening;
    useEffect(() => {
        listGames()
            .then((g) => setSaved(g.slice(0, 3)))
            .catch(() => {})
            .finally(() => setSavedRead(true));
    }, []);

    // A saved game opened from Saved games: /analysis/#game=<id>.
    useEffect(() => {
        if (!engine) return;
        const id = /#game=([\w-]+)/.exec(window.location.hash)?.[1];
        if (!id) return;
        getGame(id)
            .then((rec) => {
                if (!rec) throw new Error("That saved game isn't on this device any more.");
                return open(parsePgn(rec.pgn)[0]!);
            })
            .catch((e: Error) => setCheck({ kind: "error", text: e.message }))
            .finally(() => setOpening(false));
        // eslint-disable-next-line react-hooks/exhaustive-deps -- once the engine is ready
    }, [engine]);

    async function open(g: PgnGame) {
        if (!engine) return;
        setCheck({ kind: "checking" });
        try {
            if (engine.searching) engine.stop();
            const v = await prepareGame(engine, g);
            setGame(v);
            setGameId((n) => n + 1);
            setPly(v.uci.length);
            setOrientation(yourSide(v.tags));
            setMode("view");
            setCheck({ kind: "idle" });
        } catch (e) {
            setCheck({ kind: "error", text: (e as Error).message });
        }
    }

    // Check the pasted or uploaded text as it changes: parse here, moves by the engine.
    const checkSeq = useRef(0);
    function onText(next: string) {
        setText(next);
        const seq = ++checkSeq.current;
        if (!next.trim()) {
            setGames([]);
            setCheck({ kind: "idle" });
            return;
        }
        let parsed: PgnGame[];
        try {
            parsed = parsePgn(next);
        } catch (e) {
            setGames([]);
            setCheck({ kind: "error", text: (e as Error).message });
            return;
        }
        setGames(parsed);
        setChoice(0);
        validate(parsed, 0, seq);
    }
    function validate(parsed: PgnGame[], index: number, seq = ++checkSeq.current) {
        const g = parsed[index];
        if (!g || !g.moves.length) {
            setCheck({ kind: "error", text: "No moves found." });
            return;
        }
        if (!engine) {
            setCheck({ kind: "checking" });
            return;
        }
        setCheck({ kind: "checking" });
        readMoves(engine, g)
            .then((r) => {
                if (seq !== checkSeq.current) return;
                const who = `White: ${tagOf(r.tags, "White") ?? "?"} · Black: ${tagOf(r.tags, "Black") ?? "?"}`;
                setCheck({ kind: "ok", text: `Valid PGN · ${r.uci.length} half-moves · ${who}` });
            })
            .catch((e: Error) => {
                if (seq === checkSeq.current) setCheck({ kind: "error", text: e instanceof PgnError ? e.message : `Couldn't read it: ${e.message}` });
            });
    }
    // Once the engine is up, check what was pasted before it was ready.
    useEffect(() => {
        if (engine && games.length && check.kind === "checking") validate(games, choice);
        // eslint-disable-next-line react-hooks/exhaustive-deps -- only when the engine arrives
    }, [engine]);

    async function readFile(file: File | undefined) {
        if (!file) return;
        if (file.size > MAX_FILE) {
            setCheck({ kind: "error", text: `That file is ${(file.size / 1048576).toFixed(1)} MB; the most Ply reads is 5 MB.` });
            return;
        }
        onText(await file.text());
        setTab("paste");
    }

    // Ply's analysis of the position shown (stopped and restarted as you step).
    const [panel, setPanel] = useState<{ key: string; view: SearchView; nowMs: number; thinking: boolean } | null>(null);
    const [pvSan, setPvSan] = useState<{ key: string; pv: string; san: string[] } | null>(null);
    const live = useRef<{ key: string; view: SearchView; startedAt: number; done: boolean } | null>(null);
    const sanAsked = useRef("");
    const throttle = useRef<ReturnType<typeof createThrottle> | null>(null);
    useEffect(() => {
        if (!engine) return;
        const th = createThrottle(() => {
            const s = live.current;
            if (!s) return;
            setPanel({ key: s.key, view: s.view, nowMs: performance.now() - s.startedAt, thinking: !s.done });
            const pv = s.view.pv.slice(0, 8);
            const k = `${s.key}|${pv.join(" ")}`;
            if (!s.done && pv.length && sanAsked.current !== k) {
                sanAsked.current = k;
                engine
                    .san(pv)
                    .then((san) => setPvSan({ key: s.key, pv: pv.join(" "), san }))
                    .catch(() => {});
            }
        });
        throttle.current = th;
        const tick = setInterval(() => live.current && !live.current.done && th.poke(), 250);
        return () => {
            th.stop();
            clearInterval(tick);
        };
    }, [engine]);
    useEffect(() => {
        // In the Android app's background nothing is analysed (the app stopped
        // the search); on return the position shown is analysed again.
        if (!engine || !game || mode !== "view" || away) return;
        const fen = game.fens[ply];
        if (!fen) return;
        const key = `${gameId}:${ply}`;
        if (engine.searching) engine.stop();
        live.current = { key, view: emptySearch(sideToMoveOf(fen)), startedAt: performance.now(), done: false };
        throttle.current?.poke();
        engine.position(fen);
        engine
            .go(`movetime ${ANALYSIS_MS}`, {
                onInfo: (info) => {
                    const s = live.current;
                    if (!s || s.key !== key) return;
                    s.view = addInfo(s.view, info);
                    throttle.current?.poke();
                },
            })
            .then(() => {
                if (live.current?.key === key) live.current.done = true;
                throttle.current?.poke();
            })
            .catch(() => {});
    }, [engine, game, gameId, ply, mode, away]);

    // Keys: ← → Home End step through the game (not in the PGN text box).
    const total = game?.uci.length ?? 0;
    const totalRef = useRef(total);
    useEffect(() => {
        totalRef.current = total;
    });
    useEffect(() => {
        const onKey = (e: KeyboardEvent) => {
            const t = e.target as HTMLElement | null;
            if (t?.closest('[role="group"][aria-label^="Chess board"], input, select, textarea, [role="dialog"]')) return;
            const n = totalRef.current;
            const go = (f: (p: number) => number) => {
                e.preventDefault();
                setPly((p) => Math.max(0, Math.min(n, f(p))));
            };
            if (e.key === "ArrowLeft") go((p) => p - 1);
            else if (e.key === "ArrowRight") go((p) => p + 1);
            else if (e.key === "Home") go(() => 0);
            else if (e.key === "End") go(() => n);
        };
        window.addEventListener("keydown", onKey);
        return () => window.removeEventListener("keydown", onKey);
    }, []);

    const shown = panel && panel.key === `${gameId}:${ply}` ? panel : null;
    const view = shown?.view ?? null;
    const lineTokens =
        shown && pvSan && pvSan.key === shown.key && pvSan.pv === shown.view.pv.slice(0, 8).join(" ")
            ? numberLine(pvSan.san, Number((game?.fens[ply] ?? "").split(" ")[5] ?? 1), shown.view.mover)
            : null;
    const fen = game?.fens[ply] ?? "";
    const exportPgn = () => game && downloadText(writePgn({ tags: game.tags, san: game.san, result: game.result, startFen: game.startFen }), "ply-analysis.pgn");
    const [copied, setCopied] = useState(false);
    const copyFen = async () => {
        if (await copyText(fen)) {
            setCopied(true);
            setTimeout(() => setCopied(false), 1500);
        }
    };

    const statusLine = error
        ? `Engine error: ${error}`
        : block
          ? BLOCK_STATUS[block]
          : !engine
            ? "Loading Ply…"
            : null;

    const header = (
        <header className={ui.backHeader}>
            <Link href="/" aria-label="Back to home" className={ui.iconButton}>
                <Icon name="chevL" />
            </Link>
            <div className={styles.titles}>
                <h1 className={styles.title}>{mode === "view" && game ? gameTitle(game) : "Analyse a game"}</h1>
                <span className={styles.subtitle}>
                    {mode === "view" && game
                        ? `${tagOf(game.tags, "Date") ?? ""} · ${RESULT[game.result] ?? game.result}`.replace(/^ · /, "")
                        : statusLine ?? "Paste a PGN, drop a file, or open a saved game"}
                </span>
            </div>
            {mode === "view" && (
                <button type="button" aria-label="Import PGN" className={ui.iconButton} onClick={() => setMode("import")}>
                    <Icon name="upload" />
                </button>
            )}
        </header>
    );

    const importer = (
        <div className={styles.import}>
            <div className={styles.tabs} role="tablist">
                <button type="button" role="tab" aria-selected={tab === "paste"} onClick={() => setTab("paste")}>
                    Paste PGN
                </button>
                <button type="button" role="tab" aria-selected={tab === "upload"} onClick={() => setTab("upload")}>
                    Upload file
                </button>
            </div>
            {tab === "paste" ? (
                <>
                    <label htmlFor="pgn-text" className={styles.label}>
                        PGN text
                    </label>
                    <textarea
                        id="pgn-text"
                        className={`${styles.text} ${check.kind === "error" ? styles.textError : check.kind === "ok" ? styles.textOk : ""}`}
                        spellCheck={false}
                        value={text}
                        placeholder={'[Event "Casual game"]\n[White "You"]\n[Black "Ply (Medium)"]\n\n1. e4 e5 2. Nf3 Nc6 *'}
                        onChange={(e) => onText(e.target.value)}
                    />
                </>
            ) : (
                <div
                    className={`${styles.drop} ${dragging ? styles.dropOver : ""}`}
                    onDragOver={(e: DragEvent) => {
                        e.preventDefault();
                        setDragging(true);
                    }}
                    onDragLeave={() => setDragging(false)}
                    onDrop={(e: DragEvent) => {
                        e.preventDefault();
                        setDragging(false);
                        void readFile(e.dataTransfer.files[0]);
                    }}
                >
                    <Icon name="file" size={28} />
                    <span>
                        Drop a <code>.pgn</code> file here, or
                    </span>
                    <label className={styles.browse}>
                        Browse files
                        <input type="file" accept=".pgn,application/x-chess-pgn,text/plain" onChange={(e) => void readFile(e.target.files?.[0])} />
                    </label>
                </div>
            )}
            {games.length > 1 && (
                <div className={styles.pick}>
                    <span className={styles.label}>{games.length} games in this PGN: pick one</span>
                    <select
                        aria-label="Game"
                        value={choice}
                        onChange={(e) => {
                            setChoice(Number(e.target.value));
                            validate(games, Number(e.target.value));
                        }}
                    >
                        {games.map((g, i) => (
                            <option key={i} value={i}>
                                {i + 1}. {gameTitle(g)} {tag(g, "Result") ?? g.result ?? ""}
                            </option>
                        ))}
                    </select>
                </div>
            )}
            {check.kind !== "idle" && (
                <p className={`${styles.check} ${styles[check.kind]}`} role="status" aria-live="polite">
                    {check.kind === "ok" && <Icon name="check" size={16} />}
                    {check.kind === "checking" ? "Checking…" : check.text}
                </p>
            )}
            {!!saved.length && (
                <div className={styles.savedList}>
                    <div className={styles.savedHead}>
                        <span className={styles.label}>Or open one of your saved games</span>
                        <Link href="/saved/" className={styles.seeAll}>
                            See all
                        </Link>
                    </div>
                    {saved.map((g) => (
                        <button key={g.id} type="button" className={styles.savedItem} onClick={() => open(parsePgn(g.pgn)[0]!)}>
                            <MiniBoard fen={g.finalFen} size={44} orientation={g.humanSide} />
                            <span className={styles.savedText}>
                                <span className={styles.savedTitle}>You vs Ply · {g.strength}</span>
                                <span className={styles.savedSub}>{Math.ceil(g.plies / 2)} moves</span>
                            </span>
                            <span className={`${styles.pill} ${styles[g.yours]}`}>{g.yours === "win" ? "Win" : g.yours === "loss" ? "Loss" : "Draw"}</span>
                        </button>
                    ))}
                </div>
            )}
            <div className={styles.importButtons}>
                {game && (
                    <button type="button" className={styles.secondary} onClick={() => setMode("view")}>
                        Cancel
                    </button>
                )}
                <button
                    type="button"
                    className={ui.primaryButton}
                    style={{ flex: 1 }}
                    disabled={check.kind !== "ok" || !engine}
                    onClick={() => games[choice] && open(games[choice]!)}
                >
                    <Icon name="analysis" size={20} />
                    Analyse game
                </button>
            </div>
        </div>
    );

    const engineScreen =
        error || block ? (
            <EngineStatus state="error" detail={error ?? BLOCK_DETAIL[block!]} tooOld={!error && block === "too-old"} />
        ) : !engine ? (
            <EngineStatus state="loading" />
        ) : null;

    if (mode === "import" || !game) {
        return (
            <AppShell active="analysis">
                {engineScreen}
                <PageMain className={wide ? styles.importWide : styles.page} ready={ready}>
                    {header}
                    {importer}
                </PageMain>
            </AppShell>
        );
    }

    const board = (
        <Board
            fen={fen}
            legalMoves={[]}
            orientation={orientation}
            interactive={false}
            lastMove={ply > 0 ? (game.uci[ply - 1] ?? null) : null}
            check={game.checks[ply] ?? false}
            arrow={view?.pv[0] ?? null}
            onMove={() => {}}
        />
    );
    const nav = (label?: string) => <MoveNav ply={ply} total={total} onGo={(p) => setPly(Math.max(0, Math.min(total, p)))} label={label} />;
    const moves = (
        <MoveList
            moves={game.san}
            current={ply - 1}
            firstMoveNo={Number(game.startFen.split(" ")[5] ?? 1)}
            blackFirst={game.startFen.split(" ")[1] === "b"}
            maxRows={wide ? undefined : 2}
            onSelect={(i) => setPly(i + 1)}
        />
    );
    const panelEl = (compact: boolean) => (
        <ThinkingPanel
            view={view}
            line={lineTokens}
            thinking={!!shown?.thinking}
            nowMs={shown?.nowMs ?? 0}
            compact={compact}
            status={shown?.thinking ? "Ply is analysing" : view ? "Ply’s view" : "Ply will analyse this position"}
        />
    );
    const actions = (
        <div className={styles.actions}>
            <button type="button" onClick={exportPgn}>
                <Icon name="download" size={18} />
                Export PGN
            </button>
            <button type="button" onClick={copyFen}>
                <Icon name="copy" size={18} />
                {copied ? "Copied" : "Copy FEN"}
            </button>
            <button type="button" aria-label="Flip board" onClick={() => setOrientation((o) => other(o))}>
                <Icon name="flip" size={18} />
            </button>
        </div>
    );

    return (
        <AppShell active="analysis">
            {engineScreen}
            {wide ? (
                <PageMain className={styles.wide} ready={ready}>
                    <div className={styles.boardColumn}>
                        <div className={styles.evalVertical}>
                            <EvalBar score={view?.score ?? null} orientation="vertical" thinking={!!shown?.thinking} />
                        </div>
                        <div className={styles.boardBox}>{board}</div>
                    </div>
                    <aside className={styles.aside}>
                        {header}
                        <p className={styles.where}>
                            {moveLabel(game, ply)} · Move {ply} of {total} · ← → to step
                        </p>
                        {panelEl(false)}
                        <section className={styles.movesBox} aria-label="Moves" tabIndex={0}>
                            <span className={styles.label}>Moves</span>
                            {moves}
                            {nav()}
                        </section>
                        <code className={styles.fen}>{fen}</code>
                        {actions}
                    </aside>
                </PageMain>
            ) : (
                <PageMain className={styles.page} ready={ready}>
                    {header}
                    <div className={styles.evalRow}>
                        <EvalBar score={view?.score ?? null} orientation="horizontal" thinking={!!shown?.thinking} />
                        <span className={styles.evalScore}>{view?.score ? scoreText(view.score) : ""}</span>
                    </div>
                    {board}
                    <div className={styles.navRow}>{nav(moveLabel(game, ply))}</div>
                    <div className={styles.panelBox}>{panelEl(true)}</div>
                    <div className={styles.movesPhone} onClick={(e) => !(e.target as Element).closest("button") && game.san.length > 0 && setSheet(true)}>
                        {moves}
                        <AllMovesButton onOpen={() => setSheet(true)} disabled={!game.san.length} />
                    </div>
                    {actions}
                    <MovesSheet open={sheet} onClose={closeSheet} current={ply - 1}>
                        <MoveList
                            moves={game.san}
                            current={ply - 1}
                            firstMoveNo={Number(game.startFen.split(" ")[5] ?? 1)}
                            blackFirst={game.startFen.split(" ")[1] === "b"}
                            onSelect={(i) => setPly(i + 1)}
                        />
                    </MovesSheet>
                </PageMain>
            )}
        </AppShell>
    );
}
