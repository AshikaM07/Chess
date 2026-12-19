"use client";

import dynamic from "next/dynamic";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useCallback, useEffect, useReducer, useRef, useState, useSyncExternalStore } from "react";
import { capturedPieces, sideToMoveOf } from "@/lib/board";
import {
    canExport,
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
// PGN export and the saved-game record load when first needed (DESIGN.md,
// Weeks 10-11 cuts): the PGN writer isn't part of Play's first load.
const loadExport = () => import("@/lib/export");
import { getGame, saveGame } from "@/lib/store";
import { loadCurrent, saveCurrent, takeNewGameRequest, type NewGameRequest } from "@/lib/session";
import { loadPrefs } from "@/lib/prefs";
import AppShell, { NAV_ITEMS } from "./AppShell";
import { createPlyEngine, type PlyEngine } from "@/lib/ply-engine";
import { pauseCount } from "@/lib/native";
import { BLOCK_DETAIL, BLOCK_STATUS, engineBlock } from "@/lib/support";
import { useAway, usePausedClock } from "@/lib/native-hooks";
import { TIME_CONTROLS, clockGoParams, flagged, newClock, press, startClock, stopClock, type Clock } from "@/lib/clock";
import { DEFAULT_SETTINGS, depthCap, goParams, settingsText, strengthLabel, type GameSettings } from "@/lib/strength";
import { addInfo, createThrottle, emptySearch, numberLine, scoreText, speedText, type SearchView } from "@/lib/thinking";
import Board from "./Board";
import ClockText from "./ClockText";
import MoveList, { MoveNav } from "./MoveList";
import MovesSheet, { AllMovesButton } from "./MovesSheet";
import EngineStatus from "./EngineStatus";
import EvalBar from "./EvalBar";
import Icon from "./Icon";
import PlayerBar from "./PlayerBar";
import ThinkingPanel from "./ThinkingPanel";
import { legalSample, type LegalSample } from "@/lib/timing";

// Shown at the end of a game or on a tap, so not in Play's first load; the
// game-over window is fetched as soon as the engine is ready (see below).
const loadGameOver = () => import("./GameOverModal");
const GameOverModal = dynamic(loadGameOver, { ssr: false });
const WhyDialog = dynamic(() => import("./WhyDialog"), { ssr: false });
// /play/?timing only.
const TimingCheck = dynamic(() => import("./TimingCheck"), { ssr: false });
import { holdRegistration } from "@/lib/pwa";
import styles from "./Play.module.css";
import { OfflineChip } from "./PwaUi";

const noSubscribe = () => () => {};

const REASONS: Record<Outcome["reason"], string> = {
    checkmate: "checkmate",
    stalemate: "stalemate",
    insufficient: "insufficient material",
    repetition: "threefold repetition",
    fifty: "the 50-move rule",
    resignation: "resignation",
    timeout: "time",
};

function statusText(g: GameState, o: Outcome | null): string {
    if (o) {
        if (!o.winner) return `Draw by ${REASONS[o.reason]}.`;
        const who = o.winner === g.humanSide ? "You win" : "Ply wins";
        if (o.reason === "timeout") return `${who} on time (${o.result}).`;
        return `${who} by ${REASONS[o.reason]} (${o.result}).`;
    }
    if (sideToMove(g) === g.humanSide) return g.legal?.check ? "Your move: you are in check." : "Your move.";
    return "Ply is thinking…";
}

// "Show Ply's thinking", remembered in localStorage (read through
// useSyncExternalStore, so the static pre-render and the browser agree).
const SHOW_KEY = "ply.showThinking";
const showListeners = new Set<() => void>();
const subscribeShow = (fn: () => void) => {
    showListeners.add(fn);
    window.addEventListener("storage", fn);
    return () => {
        showListeners.delete(fn);
        window.removeEventListener("storage", fn);
    };
};
const readShow = () => {
    try {
        return localStorage.getItem(SHOW_KEY) !== "false";
    } catch {
        return true;
    }
};
const writeShow = (v: boolean) => {
    try {
        localStorage.setItem(SHOW_KEY, String(v));
    } catch {
        // private mode: the toggle still works for this page
    }
    showListeners.forEach((fn) => fn());
};

// Wide screens get the desktop layout (board beside the panel).
const WIDE = "(min-width: 1024px)";
const subscribeWide = (fn: () => void) => {
    const m = window.matchMedia?.(WIDE);
    m?.addEventListener("change", fn);
    return () => m?.removeEventListener("change", fn);
};

/** The search being shown in the panel: filled from info lines, rendered through a throttle. */
interface LiveSearch {
    key: string;
    view: SearchView;
    startedAt: number;
    done: boolean;
    fullmove: number;
}
interface PanelState {
    key: string;
    view: SearchView;
    nowMs: number;
    thinking: boolean;
    fullmove: number;
}

/**
 * The play screen (design canvas "Play"): a game against Ply, which runs in
 * a Web Worker on this device. Rules come from the engine (legalmoves)
 * after every move; notation from the engine (san).
 */
export default function Play({ createEngine = createPlyEngine }: { createEngine?: () => PlyEngine }) {
    const [game, dispatch] = useReducer(gameReducer, undefined, () => newGame("white"));
    const [engine, setEngine] = useState<PlyEngine | null>(null);
    const [error, setError] = useState<string | null>(null);
    // Settings of the game being played, and the New game sheet's draft.
    const [settings, setSettings] = useState<GameSettings>(DEFAULT_SETTINGS);
    const [menuOpen, setMenuOpen] = useState(false);
    const [whyOpen, setWhyOpen] = useState(false);
    const router = useRouter();
    const [flipped, setFlipped] = useState(false);
    const [tab, setTab] = useState<"thinking" | "moves">("thinking");
    // Phones: the whole game in a sheet over the bottom half.
    const [sheet, setSheet] = useState(false);
    const closeSheet = useCallback(() => setSheet(false), []);
    // A past position being looked at (plies from the start), tied to the
    // game epoch it was chosen in; null shows the live game. Viewing reads
    // only stored FENs and check flags: nothing is sent to the engine.
    const [browse, setBrowse] = useState<{ epoch: number; ply: number } | null>(null);
    // When the game began (PGN Date), and whether its game-over modal was closed.
    const [startedAt, setStartedAt] = useState(() => new Date());
    const [overClosed, setOverClosed] = useState<number | null>(null);
    const [copied, setCopied] = useState(false);
    const [timing, setTiming] = useState<Timings>({});
    const [panel, setPanel] = useState<PanelState | null>(null);
    // The game epoch an Undo made: until your next move the panel says why
    // it's empty (Ply searches only on its own turn).
    const [undoneEpoch, setUndoneEpoch] = useState<number | null>(null);
    const [pvSan, setPvSan] = useState<{ key: string; pv: string; san: string[] } | null>(null);
    // A clock game's clocks: the ref is the authority (read in engine
    // callbacks without stale closures), the state is for rendering.
    const clockRef = useRef<Clock | null>(null);
    const [clock, setClockState] = useState<Clock | null>(null);
    const updateClock = useCallback((fn: (c: Clock | null) => Clock | null) => {
        clockRef.current = fn(clockRef.current);
        setClockState(clockRef.current);
    }, []);

    // A move in a clock game: charge the mover, or report the flag if it
    // fell before the move. False if the flag fell.
    const pressClock = useCallback((): boolean => {
        const c = clockRef.current;
        if (!c?.running) return true;
        const now = performance.now();
        const side = flagged(c, now);
        if (side) {
            updateClock((x) => x && stopClock(x, now));
            dispatch({ type: "flag", side });
            return false;
        }
        updateClock((x) => x && press(x, now));
        return true;
    }, [updateClock]);
    // Why the engine can't start in this browser (lib/support), null if it can; undefined in the server's HTML.
    const block = useSyncExternalStore(noSubscribe, engineBlock, () => undefined);
    const isolated = block === undefined ? null : block === null;
    const showThinking = useSyncExternalStore(subscribeShow, readShow, () => true);
    // The Android app in the background (lib/native.ts): no search, clocks stopped.
    const away = useAway();
    // Bumped when a search cut short by the background is thrown away, so Ply searches again.
    const [retry, setRetry] = useState(0);
    const wide = useSyncExternalStore(subscribeWide, () => window.matchMedia?.(WIDE).matches ?? false, () => false);
    // /play/?timing: the hidden legal-moves timing check (TimingCheck).
    const timingMode = useSyncExternalStore(noSubscribe, () => new URLSearchParams(window.location.search).has("timing"), () => false);
    // False in the server's HTML and until React runs it: controls render
    // disabled until then, so nothing looks tappable before it works.
    const hydrated = useSyncExternalStore(noSubscribe, () => true, () => false);
    const probe = useRef<((s: LegalSample) => void) | null>(null);

    // Start the engine once the page is known to be cross-origin isolated.
    useEffect(() => {
        if (!isolated) return;
        const ply = createEngine();
        const t0 = performance.now();
        holdRegistration(ply.init())
            .then(() => {
                setTiming((t) => ({ ...t, loadMs: Math.round(performance.now() - t0) }));
                if (new URLSearchParams(window.location.search).has("timing")) ply.send("plytiming on");
                setEngine(ply);
            })
            .catch((e: Error) => setError(e.message));
        return () => ply.quit();
    }, [createEngine, isolated]);

    // The live search and its throttled renders (at most once per frame and
    // 10 a second). Each render also asks the engine for the PV in SAN while
    // the search runs: the engine still has the search's position then.
    const live = useRef<LiveSearch | null>(null);
    const sanAsked = useRef("");
    const throttle = useRef<ReturnType<typeof createThrottle> | null>(null);
    useEffect(() => {
        if (!engine) return;
        const th = createThrottle(() => {
            const s = live.current;
            if (!s) return;
            setPanel({ key: s.key, view: s.view, nowMs: performance.now() - s.startedAt, thinking: !s.done, fullmove: s.fullmove });
            const pv = s.view.pv.slice(0, 8);
            const pvKey = `${s.key}|${pv.join(" ")}`;
            if (!s.done && pv.length && sanAsked.current !== pvKey) {
                sanAsked.current = pvKey;
                engine
                    .san(pv)
                    .then((san) => setPvSan({ key: s.key, pv: pv.join(" "), san }))
                    .catch(() => {});
            }
        });
        throttle.current = th;
        // The clock in the panel moves on between info lines.
        const tick = setInterval(() => {
            if (live.current && !live.current.done) th.poke();
        }, 250);
        return () => {
            th.stop();
            clearInterval(tick);
        };
    }, [engine]);

    // After every move (and on new game or undo), ask the engine for the
    // legal moves and status of the new position. A search still running is
    // stopped first; its bestmove is dropped by the reducer (older epoch).
    const asked = useRef("");
    useEffect(() => {
        if (!engine || game.legal) return;
        const key = `${game.epoch}:${game.moves.length}`;
        if (asked.current === key) return;
        asked.current = key;
        // The timing check (?timing) also follows the worker's timing lines.
        const sentAt = performance.timeOrigin + performance.now();
        const stamps: string[] = [];
        const offStamps = timingMode ? engine.onLine((l) => l.startsWith("plytiming ") && stamps.push(l)) : null;
        const stampsDone = timingMode ? engine.waitFor(/^plytiming legalmoves /, 10000, "plytiming") : null;
        const stopped = engine.searching;
        if (engine.searching) engine.stop();
        engine.send(positionCommand(game));
        const { epoch } = game;
        const ply = game.moves.length;
        const t0 = performance.now();
        engine
            .legalMoves()
            .then((legal) => {
                const repliedAt = performance.timeOrigin + performance.now();
                setTiming((t) => ({ ...t, legalMs: Math.round((performance.now() - t0) * 10) / 10 }));
                stampsDone
                    ?.then(() => probe.current?.(legalSample(sentAt, repliedAt, stamps, stopped)))
                    .catch(() => {})
                    .finally(() => offStamps?.());
                // A clock game: the side to move's clock starts once its position is
                // answered (the first position, or a resumed game's).
                const c = clockRef.current;
                if (c && !c.running && legal.status === "ongoing" && !outcome(gameRef.current)) {
                    clockRef.current = startClock(c, sideToMoveOf(legal.fen), performance.now());
                    setClockState(clockRef.current);
                }
                dispatch({ type: "legal", epoch, ply, legal });
            })
            .catch((e: Error) => {
                if (engine.error) setError(e.message);  // else closed on unmount
            });
    }, [engine, game, timingMode]);

    // Ply's turn: search the position the engine already has (the
    // legalmoves request above set it), show the search, then play the
    // bestmove: its SAN is asked for before the position changes.
    const searched = useRef("");
    useEffect(() => {
        if (!engine || !engineToMove(game) || away) return;
        const key = `${game.epoch}:${game.moves.length}`;
        if (searched.current === key) return;
        searched.current = key;
        const round = pauseCount();
        const { epoch } = game;
        const ply = game.moves.length;
        const fen = displayFen(game);
        live.current = {
            key,
            view: emptySearch(sideToMoveOf(fen)),
            startedAt: performance.now(),
            done: false,
            fullmove: Number(fen.split(" ")[5] ?? 1),
        };
        throttle.current?.poke();
        const c = clockRef.current;
        const params = settings.clock && c ? clockGoParams(c, sideToMoveOf(fen), performance.now(), depthCap(settings.strength)) : goParams(settings);
        engine
            .go(params, {
                onInfo: (info) => {
                    const s = live.current;
                    if (!s || s.key !== key) return;
                    s.view = addInfo(s.view, info);
                    throttle.current?.poke();
                },
            })
            .then((bm) => {
                if (pauseCount() !== round) {
                    // The app went to the background and stopped this search:
                    // its move is thrown away and Ply searches again on return.
                    if (live.current?.key === key) live.current.done = true;
                    throttle.current?.poke();
                    searched.current = "";
                    setRetry((n) => n + 1);
                    return;
                }
                if (live.current?.key === key) {
                    live.current.done = true;
                    const nps = live.current.view.nps;
                    if (nps) setTiming((t) => ({ ...t, nps }));
                    // The final line in SAN, asked before the position changes: a
                    // quick search can end before the panel's first update asked.
                    const pv = live.current.view.pv.slice(0, 8);
                    const pvKey = `${key}|${pv.join(" ")}`;
                    if (pv.length && sanAsked.current !== pvKey) {
                        sanAsked.current = pvKey;
                        engine
                            .san(pv)
                            .then((san) => setPvSan({ key, pv: pv.join(" "), san }))
                            .catch(() => {});
                    }
                }
                throttle.current?.poke();
                if (!pressClock()) return;  // Ply's flag fell first
                engine
                    .san([bm.move])
                    .then(([san]) => san && dispatch({ type: "san", epoch, ply, san }))
                    .catch(() => {});
                dispatch({ type: "move", uci: bm.move, epoch, ply });
            })
            .catch((e: Error) => {
                if (engine.error) setError(e.message);  // else closed on unmount
            });
    }, [engine, game, settings, pressClock, away, retry]);

    // The latest game and engine, for the flag watcher's timer.
    const gameRef = useRef(game);
    const engineRef = useRef(engine);
    useEffect(() => {
        gameRef.current = game;
        engineRef.current = engine;
    });

    // Undo makes a new epoch (the reducer bumps it); the panel's note follows it.
    const undo = () => {
        const g = gameRef.current;
        if (!canUndo(g)) return;
        setUndoneEpoch(g.epoch + 1);
        dispatch({ type: "undo" });
    };

    // The Android app in the background: the clocks stop, and start again on return.
    const isOver = useCallback(() => !!outcome(gameRef.current), []);
    usePausedClock(away, clockRef, updateClock, isOver);

    // Watch for a flag while a clock runs; stop the clocks when the game ends.
    useEffect(() => {
        if (!clock?.running) return;
        const watch = setInterval(() => {
            const c = clockRef.current;
            if (!c?.running) return;
            if (outcome(gameRef.current)) {
                updateClock((x) => x && stopClock(x, performance.now()));
                return;
            }
            const side = flagged(c, performance.now());
            if (side) {
                updateClock((x) => x && stopClock(x, performance.now()));
                if (engineRef.current?.searching) engineRef.current.stop();
                dispatch({ type: "flag", side });
            }
        }, 100);
        return () => clearInterval(watch);
    }, [clock?.running, updateClock]);

    // ← → Home End step through the moves, except where the keys already
    // mean something: on the board (square focus) and in form fields.
    const movesRef = useRef(game.moves.length);
    const epochRef = useRef(game.epoch);
    useEffect(() => {
        movesRef.current = game.moves.length;
        epochRef.current = game.epoch;
    });
    useEffect(() => {
        const onKey = (e: KeyboardEvent) => {
            const t = e.target as HTMLElement | null;
            if (t?.closest('[role="group"][aria-label^="Chess board"], input, select, textarea, [role="dialog"]')) return;
            const total = movesRef.current;
            const step = (f: (ply: number) => number) => {
                e.preventDefault();
                setBrowse((v) => {
                    const cur = v && v.epoch === epochRef.current && v.ply < total ? v.ply : total;
                    const next = Math.max(0, Math.min(total, f(cur)));
                    return next >= total ? null : { epoch: epochRef.current, ply: next };
                });
            };
            if (e.key === "ArrowLeft") step((p) => p - 1);
            else if (e.key === "ArrowRight") step((p) => p + 1);
            else if (e.key === "Home") step(() => 0);
            else if (e.key === "End") step(() => total);
        };
        window.addEventListener("keydown", onKey);
        return () => window.removeEventListener("keydown", onKey);
    }, []);

    // Opening Play: Home's new-game request, else the game in progress
    // (resumed: its moves, the engine's answers, settings, clocks), else a
    // new game at the default strength from Settings.
    const opened = useRef(false);
    /** Set when Play reopens a game that had already ended (with its saved id, if known). */
    const restoredEnded = useRef<{ id?: string } | null>(null);
    /** The finished game's id in Saved games (for Analyse, and kept with the game in progress). */
    const [savedId, setSavedId] = useState<{ epoch: number; id: string } | null>(null);
    useEffect(() => {
        let live = true;
        (async () => {
            const request = await takeNewGameRequest().catch(() => undefined);
            if (!live) return;
            if (request) {
                opened.current = true;
                return start(request);
            }
            const current = await loadCurrent().catch(() => undefined);
            if (!live) return;
            if (current && current.game.moves.length) {
                opened.current = true;
                // A game that had already ended was saved when it ended: never
                // again (deleted from Saved, it stayed deleted; reopened, it
                // made a copy). Its saved id, kept with it, brings back Analyse.
                if (outcome(current.game)) restoredEnded.current = { id: current.savedId };
                setSettings(current.settings);
                setStartedAt(new Date(current.startedAt));
                updateClock(() => current.clock);
                dispatch({ type: "restore", state: current.game });
                return;
            }
            const prefs = await loadPrefs().catch(() => null);
            if (!live) return;
            opened.current = true;
            if (prefs) setSettings((s) => ({ ...s, strength: prefs.defaultStrength }));
        })();
        return () => {
            live = false;
        };
        // eslint-disable-next-line react-hooks/exhaustive-deps -- once, when Play opens
    }, []);

    // The game in progress, kept on the device for Home's "Continue game"
    // (not before the step above has read the saved one: the blank game Play
    // starts with would overwrite it).
    useEffect(() => {
        if (!opened.current) return;
        const id = savedId?.epoch === game.epoch ? savedId.id : undefined;
        saveCurrent({ game, settings, startedAt: startedAt.getTime(), clock: clockRef.current, savedId: id }, performance.now()).catch(() => {});
    }, [game, settings, startedAt, clock, savedId]);

    // The game-over window, fetched once the engine is ready (after the first
    // load), so it opens at once when a game ends.
    useEffect(() => {
        if (engine) void loadGameOver();
    }, [engine]);

    // Every finished game is saved on this device (Saved games), once its
    // SAN is all back from the engine.
    const savedEpoch = useRef<number | null>(null);
    useEffect(() => {
        if (savedEpoch.current === game.epoch || !outcome(game)) return;
        const restored = restoredEnded.current;
        if (restored) {
            // Reopened after it ended: already saved (see the step that reads it).
            restoredEnded.current = null;
            savedEpoch.current = game.epoch;
            const { epoch } = game;
            if (restored.id) {
                const id = restored.id;
                // Analyse only while the game is still in Saved.
                getGame(id)
                    .then((g) => g && setSavedId({ epoch, id }))
                    .catch(() => {});
            }
            return;
        }
        if (!canExport(game)) return;
        savedEpoch.current = game.epoch;
        const { epoch } = game;
        loadExport()
            .then(async ({ savedRecord }) => {
                const rec = savedRecord(game, settings, startedAt);
                if (!rec) return;
                await saveGame(rec);
                setSavedId({ epoch, id: rec.id });
            })
            .catch((e: Error) => console.warn("Ply: couldn't save the game:", e.message));
    }, [game, settings, startedAt]);

    const humanMove = (uci: string) => {
        if (!pressClock()) return;
        const { epoch } = game;
        const ply = game.moves.length;
        engine
            ?.san([uci])
            .then(([san]) => san && dispatch({ type: "san", epoch, ply, san }))
            .catch(() => {});
        dispatch({ type: "move", uci });
    };

    const o = outcome(game);
    const viewPly = browse && browse.epoch === game.epoch && browse.ply < game.moves.length ? browse.ply : null;
    const fen = viewPly !== null ? (game.fens[viewPly] ?? displayFen(game)) : displayFen(game);
    const goTo = (ply: number) => setBrowse(ply >= game.moves.length ? null : { epoch: game.epoch, ply: Math.max(0, ply) });
    const orientation = flipped ? other(game.humanSide) : game.humanSide;
    const thinkingNow = !!engine && engineToMove(game);
    const caps = capturedPieces(fen);
    const plySide = other(game.humanSide);
    const capOf = (side: Side) => (side === "white" ? caps.byWhite : caps.byBlack);
    const leadOf = (side: Side) => {
        const lead = side === "white" ? caps.lead : -caps.lead;
        return lead > 0 ? `+${lead}` : "";
    };
    function start(request: NewGameRequest) {
        const side = request.side === "random" ? (Math.random() < 0.5 ? "white" : "black") : request.side;
        const chosen = request.settings;
        setFlipped(false);
        setSettings(chosen);
        setStartedAt(new Date());
        setOverClosed(null);
        const tc = TIME_CONTROLS.find((t) => t.id === chosen.clock)?.tc;
        updateClock(() => (tc ? newClock(tc) : null));
        setPanel(null);
        live.current = null;
        dispatch({ type: "newGame", humanSide: side });
    }

    let status: string;
    if (error) status = `Engine error: ${error}`;
    else if (block) status = BLOCK_STATUS[block];
    else if (!engine) status = "Loading Ply…";
    else status = statusText(game, o);

    // A search belongs to its game and position: after Undo or New game (a
    // new epoch) the last search describes a position that is gone, so the
    // panel and the eval bar show none until Ply searches again.
    const shown = panel && panel.key.split(":")[0] === String(game.epoch) ? panel : null;
    const view = shown?.view ?? null;
    const lineTokens =
        shown && pvSan && pvSan.key === shown.key && pvSan.pv === shown.view.pv.slice(0, 8).join(" ")
            ? numberLine(pvSan.san, shown.fullmove, shown.view.mover)
            : null;
    // The canvas: "Medium · 1.5 s per move" on a phone (the side is in your player bar), with "· You play White" on a desktop.
    const config = wide ? `${settingsText(settings)} · You play ${game.humanSide === "white" ? "White" : "Black"}` : settingsText(settings);

    const undone = undoneEpoch === game.epoch && !shown && humanToMove(game) && !outcome(game);
    const thinkingPanel = (compact: boolean) => (
        <ThinkingPanel
            view={view}
            line={lineTokens}
            thinking={thinkingNow && !!shown?.thinking}
            nowMs={shown?.nowMs ?? 0}
            compact={compact}
            empty={undone ? "Undone. Ply will think after your move." : undefined}
        />
    );
    const shownPly = viewPly ?? game.moves.length;
    const exportPgn = async () => {
        const { downloadText, gamePgn, pgnFileName } = await loadExport();
        downloadText(gamePgn(game, settings, startedAt), pgnFileName(startedAt));
    };
    const copyPgn = async () => {
        const { copyText, gamePgn } = await loadExport();
        if (await copyText(gamePgn(game, settings, startedAt))) {
            setCopied(true);
            setTimeout(() => setCopied(false), 1500);
        }
    };
    const moveList = (maxRows?: number) => (
        <>
            <MoveList
                moves={game.moves.map((m, i) => game.san[i] ?? m)}
                current={shownPly - 1}
                pending={thinkingNow && viewPly === null}
                maxRows={maxRows}
                onSelect={(i) => goTo(i + 1)}
            />
            <MoveNav ply={shownPly} total={game.moves.length} onGo={goTo} live={viewPly === null} onBackToGame={() => setBrowse(null)} />
            <div className={styles.exportRow}>
                <button type="button" onClick={copyPgn} disabled={!game.moves.length || !canExport(game)}>
                    <Icon name="copy" size={16} />
                    {copied ? "Copied" : "Copy PGN"}
                </button>
                <button type="button" onClick={exportPgn} disabled={!game.moves.length || !canExport(game)}>
                    <Icon name="download" size={16} />
                    Download
                </button>
            </div>
        </>
    );
    const controls = [
        // No takebacks in a clock game.
        { icon: "undo" as const, label: "Undo", onClick: undo, disabled: !engine || !canUndo(game) || !!settings.clock },
        { icon: "flip" as const, label: "Flip", onClick: () => setFlipped((f) => !f) },
        {
            icon: showThinking ? ("eyeoff" as const) : ("eye" as const),
            label: showThinking ? "Hide" : "Show",
            onClick: () => writeShow(!showThinking),
            pressed: !showThinking,
        },
        // Not built yet: opens the canvas's Coming soon explanation.
        { icon: "help" as const, label: "Why?", onClick: () => setWhyOpen(true), soon: true },
        { icon: "flag" as const, label: "Resign", onClick: () => dispatch({ type: "resign" }), disabled: !engine || o !== null, danger: true },
        {
            icon: "plus" as const,
            label: "New",
            onClick: () => router.push("/"),
        },
    ];
    const controlBar = (
        <nav className={wide ? styles.controlGrid : styles.controlBar} aria-label="Game controls">
            {controls.map((c) => (
                <button
                    key={c.label}
                    type="button"
                    onClick={c.onClick}
                    disabled={c.disabled || !hydrated}
                    aria-pressed={c.pressed}
                    className={c.danger ? styles.danger : undefined}
                >
                    <Icon name={c.icon} size={wide ? 18 : 22} />
                    {c.label}
                    {"soon" in c && c.soon && (wide ? <span className={styles.soonBadge}>Soon</span> : <span className={styles.soonDot} aria-label="coming soon" role="img" />)}
                </button>
            ))}
        </nav>
    );
    const board = (
        <Board
            fen={fen}
            legalMoves={viewPly === null && engine && humanToMove(game) ? game.legal!.moves : []}
            orientation={orientation}
            interactive={viewPly === null && !!engine && humanToMove(game)}
            lastMove={viewPly !== null ? (game.moves[viewPly - 1] ?? null) : (game.moves.at(-1) ?? null)}
            check={viewPly !== null ? (game.checks[viewPly] ?? false) : (game.legal?.check ?? false)}
            onMove={humanMove}
            // Also while the engine loads: taps then are kept and played once it answers.
            waiting={viewPly === null && game.legal === null && sideToMove(game) === game.humanSide && !outcome(game)}
        />
    );
    const plyBar = (
        <PlayerBar
            who="ply"
            sub={`Engine · ${strengthLabel(settings.strength)}`}
            captured={capOf(plySide)}
            diff={leadOf(plySide)}
            thinking={thinkingNow}
            clock={clock ? <ClockText clock={clock} side={plySide} /> : null}
        />
    );
    const youBar = (
        <PlayerBar
            who="you"
            sub={game.humanSide === "white" ? "White" : "Black"}
            captured={capOf(game.humanSide)}
            diff={leadOf(game.humanSide)}
            active={engine && humanToMove(game) && !clock ? "Your move" : null}
            clock={clock ? <ClockText clock={clock} side={game.humanSide} /> : null}
        />
    );
    const header = (
        <header className={styles.header}>
            {!wide && (
                <Link href="/" aria-label="Back to home" className={styles.backLink}>
                    <Icon name="chevL" />
                </Link>
            )}
            <div className={styles.titles}>
                <h1 className={styles.title}>You vs Ply</h1>
                <span className={styles.config}>{config}</span>
            </div>
            {wide ? <OfflineChip /> : <OfflineChip label="Offline ready" size="sm" />}
            {!wide && (
                <div className={styles.menuWrap}>
                    <button
                        type="button"
                        aria-label="Menu"
                        aria-haspopup="menu"
                        aria-expanded={menuOpen}
                        className={styles.iconLink}
                        onClick={() => setMenuOpen((m) => !m)}
                    >
                        <Icon name="more" size={22} />
                    </button>
                    {menuOpen && (
                        <nav className={styles.menu} aria-label="Menu" onKeyDown={(e) => e.key === "Escape" && setMenuOpen(false)}>
                            {NAV_ITEMS.filter((it) => it.id !== "play").map((it) => (
                                <Link key={it.id} href={it.href} className={styles.menuItem} onClick={() => setMenuOpen(false)}>
                                    <Icon name={it.icon} size={18} />
                                    {it.id === "analysis" ? "Import PGN" : it.id === "saved" ? "Saved games" : it.label}
                                </Link>
                            ))}
                        </nav>
                    )}
                </div>
            )}
            <p
                className={`${styles.status} ${o ? styles.over : ""} ${error ? styles.error : ""} ${engine && !o && !error ? styles.quiet : ""}`}
                role="status"
                aria-live="polite"
            >
                {status}
            </p>
        </header>
    );

    return (
        <AppShell active="play">
        {(error || block) && (
            <EngineStatus state="error" detail={error ?? BLOCK_DETAIL[block!]} tooOld={!error && block === "too-old"} />
        )}
        {!engine && !error && isolated !== false && <EngineStatus state="loading" />}
        {/* data-ready: React runs the page and the engine has answered (tests wait for it). */}
        <main className={wide ? styles.wide : styles.page} data-ready={hydrated && !!engine ? "true" : "false"} data-hydrated={hydrated ? "true" : undefined}>
            {wide ? (
                <>
                    <div className={styles.boardColumn}>
                        {showThinking && (
                            <div className={styles.evalVertical}>
                                <EvalBar score={view?.score ?? null} orientation="vertical" thinking={thinkingNow} />
                            </div>
                        )}
                        <div className={styles.boardStack}>
                            {plyBar}
                            {board}
                            {youBar}
                        </div>
                    </div>
                    <aside className={styles.aside}>
                        {header}
                        {showThinking && thinkingPanel(false)}
                        <section className={styles.movesBox} aria-label="Moves" tabIndex={0}>
                            <span className={styles.label}>Moves</span>
                            {moveList(7)}
                        </section>
                        {controlBar}
                        <Timing timing={timing} />
                    </aside>
                </>
            ) : (
                <>
                    {header}
                    {showThinking && (
                        <div className={styles.evalRow}>
                            <EvalBar score={view?.score ?? null} orientation="horizontal" thinking={thinkingNow} />
                            <span className={styles.evalScore}>{view?.score ? scoreText(view.score) : "—"}</span>
                        </div>
                    )}
                    {plyBar}
                    {board}
                    {youBar}
                    <section className={styles.sheet} aria-label="Engine and moves">
                        <div className={styles.tabs} role="tablist">
                            <button type="button" role="tab" aria-selected={tab === "thinking"} onClick={() => setTab("thinking")} disabled={!hydrated}>
                                Thinking
                            </button>
                            <button type="button" role="tab" aria-selected={tab === "moves"} onClick={() => setTab("moves")} disabled={!hydrated}>
                                Moves
                            </button>
                        </div>
                        <div className={styles.sheetBody} role="tabpanel" aria-label={tab === "thinking" ? "Thinking" : "Moves"} tabIndex={0}>
                            {tab === "thinking" ? (showThinking ? thinkingPanel(true) : <p className={styles.empty}>Ply&apos;s thinking is hidden.</p>) : (
                                <>
                                    <div className={styles.allMovesRow}>
                                        <AllMovesButton onOpen={() => setSheet(true)} disabled={!game.moves.length} />
                                    </div>
                                    {moveList(3)}
                                </>
                            )}
                        </div>
                        {controlBar}
                        <Timing timing={timing} />
                    </section>
                    <MovesSheet open={sheet} onClose={closeSheet} current={shownPly - 1}>
                        <MoveList
                            moves={game.moves.map((m, i) => game.san[i] ?? m)}
                            current={shownPly - 1}
                            pending={thinkingNow && viewPly === null}
                            onSelect={(i) => goTo(i + 1)}
                        />
                    </MovesSheet>
                </>
            )}

            {timingMode && engine && (
                <TimingCheck
                    probe={probe}
                    game={game}
                    searching={() => engine.searching}
                    move={humanMove}
                    undo={undo}
                    newGame={(strength, moveTimeMs) => start({ side: "white", settings: { strength, moveTimeMs, clock: null } })}
                    setStrength={(strength, moveTimeMs) => setSettings((x) => ({ ...x, strength, moveTimeMs }))}
                />
            )}
            {whyOpen && <WhyDialog wide={wide} onClose={() => setWhyOpen(false)} />}
            {o && overClosed !== game.epoch && (
                <GameOverModal
                    outcome={o}
                    humanSide={game.humanSide}
                    plies={game.moves.length}
                    lastSan={game.san[game.moves.length - 1] ?? null}
                    toMove={sideToMove(game)}
                    strength={strengthLabel(settings.strength)}
                    onRematch={() => start({ side: game.humanSide, settings })}
                    onNewGame={() => router.push("/")}
                    onExport={exportPgn}
                    exportReady={canExport(game)}
                    onAnalyse={savedId?.epoch === game.epoch ? () => router.push(`/analysis/#game=${savedId.id}`) : undefined}
                    onClose={() => setOverClosed(game.epoch)}
                />
            )}
        </main>
        </AppShell>
    );
}

interface Timings {
    loadMs?: number;
    legalMs?: number;
    /** Ply's speed in its last search (nodes per second). */
    nps?: number;
}

function Timing({ timing }: { timing: Timings }) {
    return (
        <p className={styles.timing} data-testid="timing">
            {timing.loadMs !== undefined && `Engine loaded in ${timing.loadMs} ms`}
            {timing.legalMs !== undefined && ` · legal moves in ${timing.legalMs} ms`}
            {timing.nps !== undefined && ` · last search ${speedText(timing.nps)}`}
        </p>
    );
}
