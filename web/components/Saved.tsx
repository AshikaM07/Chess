"use client";

import Link from "next/link";
import { useEffect, useRef, useState } from "react";
import { downloadText } from "@/lib/share";
import { APP_NOTE, isAndroid } from "@/lib/native";
import { deleteGame, listGames, type SavedGame } from "@/lib/store";
import PageMain from "./PageMain";
import AppShell from "./AppShell";
import Icon from "./Icon";
import MiniBoard from "./MiniBoard";
import PieceView from "./PieceView";
import Segmented from "./Segmented";
import styles from "./Saved.module.css";
import ui from "./ui.module.css";

type Filter = "all" | "win" | "loss" | "draw";
const PAGE = 40;
const HOW: Record<string, string> = {
    checkmate: "mate",
    resignation: "resigned",
    timeout: "time",
    stalemate: "stalemate",
    repetition: "rep.",
    fifty: "50-move",
    insufficient: "material",
};
const LABEL = { win: "Win", loss: "Loss", draw: "Draw" } as const;

/** "5 Dec" (this year) or "5 Dec 2025". */
export function shortDate(ms: number, now = new Date()): string {
    const d = new Date(ms);
    const month = d.toLocaleString("en-GB", { month: "short" });
    return d.getFullYear() === now.getFullYear() ? `${d.getDate()} ${month}` : `${d.getDate()} ${month} ${d.getFullYear()}`;
}

/** Saved games on this device (design canvas "Saved games"). */
export default function Saved() {
    const [games, setGames] = useState<SavedGame[] | null>(null);
    const [filter, setFilter] = useState<Filter>("all");
    const [confirm, setConfirm] = useState<SavedGame | null>(null);
    // The newest PAGE games first; each card draws a small board, so 500 at
    // once took ~0.8 s even on a laptop.
    const [limit, setLimit] = useState(PAGE);

    useEffect(() => {
        let live = true;
        listGames()
            .then((g) => live && setGames(g))
            .catch(() => live && setGames([]));
        return () => {
            live = false;
        };
    }, []);

    const remove = async (g: SavedGame) => {
        setConfirm(null);
        await deleteGame(g.id).catch(() => {});
        setGames((list) => (list ? list.filter((x) => x.id !== g.id) : list));
    };

    const shown = (games ?? []).filter((g) => filter === "all" || g.yours === filter);
    const header = (
        <header className={ui.backHeader}>
            <Link href="/" aria-label="Back to home" className={ui.iconButton}>
                <Icon name="chevL" />
            </Link>
            <h1 className={ui.pageTitle}>Saved games</h1>
            {!!games?.length && (
                <span className={styles.count}>
                    {games.length} {games.length === 1 ? "game" : "games"}
                </span>
            )}
        </header>
    );

    return (
        <AppShell active="saved">
            <PageMain className={styles.page} ready={games !== null}>
                {header}
                {games && games.length === 0 && (
                    <div className={styles.empty}>
                        <div className={styles.emptyArt} aria-hidden="true">
                            <div className={styles.emptyGrid}>
                                {Array.from({ length: 9 }, (_, i) => (
                                    <span key={i} />
                                ))}
                            </div>
                            <span className={styles.emptyPiece}>
                                <PieceView piece={{ color: "white", type: "N" }} />
                            </span>
                        </div>
                        <h2>No saved games yet</h2>
                        <p>Every game you finish against Ply is saved here, on this device. Nothing is uploaded.</p>
                        <Link href="/" className={ui.primaryButton} style={{ padding: "0 22px", height: 48 }}>
                            <Icon name="play" size={18} />
                            Start a game
                        </Link>
                        <Link href="/analysis/" className={styles.emptyLink}>
                            or import a PGN
                        </Link>
                    </div>
                )}
                {!!games?.length && (
                    <>
                        <div className={styles.filter}>
                            <Segmented
                                label="Filter"
                                value={filter}
                                onChange={setFilter}
                                options={[
                                    { value: "all", label: "All" },
                                    { value: "win", label: "Wins" },
                                    { value: "loss", label: "Losses" },
                                    { value: "draw", label: "Draws" },
                                ]}
                            />
                        </div>
                        <ul className={styles.list} aria-label="Saved games">
                            {shown.slice(0, limit).map((g) => (
                                <li key={g.id} className={styles.card}>
                                    <MiniBoard fen={g.finalFen} size={76} orientation={g.humanSide} />
                                    <div className={styles.info}>
                                        <div className={styles.titleRow}>
                                            <span className={styles.title}>You vs Ply · {g.strength}</span>
                                            <span className={`${styles.pill} ${styles[g.yours]}`}>{LABEL[g.yours]}</span>
                                        </div>
                                        <div className={styles.meta}>
                                            <span
                                                className={styles.side}
                                                role="img"
                                                style={{ background: g.humanSide === "white" ? "#F3EFE4" : "#2A302D" }}
                                                aria-label={`You played ${g.humanSide === "white" ? "White" : "Black"}`}
                                            />
                                            {shortDate(g.savedAt)} · {Math.ceil(g.plies / 2)} moves · {HOW[g.reason] ?? g.reason}
                                            {g.clock ? ` · ${g.clock}` : ""}
                                        </div>
                                        <div className={styles.actions}>
                                            <Link href={`/analysis/#game=${g.id}`} className={styles.open}>
                                                <Icon name="analysis" size={14} />
                                                Open in Analysis
                                            </Link>
                                            <button type="button" aria-label="Export PGN" className={styles.small} onClick={() => downloadText(g.pgn, `ply-${g.id}.pgn`)}>
                                                <Icon name="download" size={16} />
                                            </button>
                                            <button type="button" aria-label="Delete game" className={`${styles.small} ${styles.delete}`} onClick={() => setConfirm(g)}>
                                                <Icon name="trash" size={16} />
                                            </button>
                                        </div>
                                    </div>
                                </li>
                            ))}
                            {!shown.length && <li className={styles.meta}>No {filter === "win" ? "wins" : filter === "loss" ? "losses" : "draws"} yet.</li>}
                        </ul>
                        {shown.length > limit && (
                            <button type="button" className={styles.more} onClick={() => setLimit((l) => l + PAGE)}>
                                Show {Math.min(PAGE, shown.length - limit)} more ({shown.length - limit} left)
                            </button>
                        )}
                        <div className={styles.footer}>
                            <Icon name="check" size={14} />
                            {isAndroid() ? APP_NOTE : "Saved on this device only"}
                        </div>
                    </>
                )}
                {confirm && <ConfirmDelete game={confirm} onCancel={() => setConfirm(null)} onDelete={() => remove(confirm)} />}
            </PageMain>
        </AppShell>
    );
}

function ConfirmDelete({ game, onCancel, onDelete }: { game: SavedGame; onCancel: () => void; onDelete: () => void }) {
    const cancelRef = useRef<HTMLButtonElement>(null);
    useEffect(() => cancelRef.current?.focus(), []);
    return (
        <div className={styles.confirm} onClick={onCancel} onKeyDown={(e) => e.key === "Escape" && onCancel()}>
            <div role="alertdialog" aria-modal="true" aria-labelledby="del-title" className={styles.confirmBox} onClick={(e) => e.stopPropagation()}>
                <h2 id="del-title">Delete this game?</h2>
                <p>
                    You vs Ply · {game.strength}, {shortDate(game.savedAt)}. It is only on this device, so it can&apos;t be brought back.
                </p>
                <div className={styles.confirmButtons}>
                    <button ref={cancelRef} type="button" onClick={onCancel}>
                        Cancel
                    </button>
                    <button type="button" className={styles.danger} onClick={onDelete}>
                        Delete
                    </button>
                </div>
            </div>
        </div>
    );
}
