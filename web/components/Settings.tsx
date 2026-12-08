"use client";

import Link from "next/link";
import { useEffect, useState } from "react";
import { BOARD_THEMES, DEFAULT_PREFS, loadPrefs, savePrefs, type Prefs } from "@/lib/prefs";
import { STRENGTHS } from "@/lib/strength";
import { clearGames, countGames } from "@/lib/store";
import PageMain from "./PageMain";
import AppShell from "./AppShell";
import Icon, { type IconName } from "./Icon";
import { InstallRow } from "./PwaUi";
import { APP_NOTE, isAndroid } from "@/lib/native";
import PieceView from "./PieceView";
import Segmented from "./Segmented";
import styles from "./Settings.module.css";
import ui from "./ui.module.css";

/** Settings (design canvas "Settings"): kept on this device and applied on every page. */
export default function Settings() {
    const [prefs, setPrefs] = useState<Prefs>(DEFAULT_PREFS);
    const [count, setCount] = useState<number | null>(null);
    const [confirming, setConfirming] = useState(false);
    // Ready once the saved settings are read: a change before then would be
    // overwritten when they arrive.
    const [loaded, setLoaded] = useState(false);

    useEffect(() => {
        loadPrefs()
            .then(setPrefs)
            .catch(() => {})
            .finally(() => setLoaded(true));
        countGames().then(setCount).catch(() => setCount(0));
    }, []);

    const change = (p: Partial<Prefs>) => {
        const next = { ...prefs, ...p };
        setPrefs(next);
        savePrefs(next).catch(() => {});
    };

    const toggle = (id: string, icon: IconName, label: string, on: boolean, onChange: (v: boolean) => void, disabled = false, note?: string) => (
        <div className={styles.toggle} key={id}>
            <span className={styles.toggleIcon}>
                <Icon name={icon} size={20} />
            </span>
            <label htmlFor={id}>
                {label}
                {note && (
                    <>
                        {" "}
                        <span className={ui.soon}>{note}</span>
                    </>
                )}
            </label>
            <button id={id} type="button" role="switch" aria-checked={on} className={styles.switch} disabled={disabled} onClick={() => onChange(!on)} />
        </div>
    );

    return (
        <AppShell active="settings">
            <PageMain className={styles.page} ready={loaded}>
                <header className={ui.backHeader}>
                    <Link href="/" aria-label="Back to home" className={ui.iconButton}>
                        <Icon name="chevL" />
                    </Link>
                    <h1 className={ui.pageTitle}>Settings</h1>
                </header>

                <h2 className={styles.h2}>Appearance</h2>
                <section className={styles.section}>
                    <div className={styles.field}>
                        <span className={styles.fieldLabel}>Theme</span>
                        <Segmented
                            label="Theme"
                            value={prefs.theme}
                            onChange={(theme) => change({ theme })}
                            options={[
                                { value: "dark", label: <><Icon name="moon" size={16} />Dark</> },
                                { value: "light", label: <><Icon name="sun" size={16} />Light</> },
                                { value: "system", label: "System" },
                            ]}
                        />
                    </div>
                    <div className={styles.field}>
                        <span className={styles.fieldLabel}>Board colours</span>
                        <div role="radiogroup" aria-label="Board colours" className={styles.boards}>
                            {BOARD_THEMES.map((t) => (
                                <button
                                    key={t.id}
                                    type="button"
                                    role="radio"
                                    aria-checked={prefs.board === t.id}
                                    className={styles.boardChoice}
                                    onClick={() => change({ board: t.id })}
                                >
                                    <span className={styles.swatch} aria-hidden="true">
                                        <span style={{ background: t.light }} />
                                        <span style={{ background: t.dark }} />
                                        <span style={{ background: t.dark }} />
                                        <span style={{ background: t.light }} />
                                    </span>
                                    {t.label}
                                </button>
                            ))}
                        </div>
                    </div>
                    <div className={styles.field}>
                        <span className={styles.fieldLabel}>Piece set</span>
                        <div className={styles.pieces}>
                            <button type="button" aria-pressed="true" className={styles.pieceSet}>
                                <span className={styles.pieceRow} aria-hidden="true">
                                    <PieceView piece={{ color: "white", type: "K" }} />
                                    <PieceView piece={{ color: "black", type: "N" }} />
                                    <PieceView piece={{ color: "white", type: "P" }} />
                                </span>
                                Ply Flat
                            </button>
                            <button type="button" aria-pressed="false" disabled className={styles.pieceSet}>
                                <span className={`${ui.soon} ${styles.soonTag}`}>Coming soon</span>
                                Ply Line
                            </button>
                        </div>
                    </div>
                </section>

                <h2 className={styles.h2}>Board &amp; sound</h2>
                <section className={styles.toggles}>
                    {toggle("s-coords", "search", "Show coordinates", prefs.coords, (coords) => change({ coords }))}
                    {toggle("s-dots", "check", "Show legal-move dots", prefs.dots, (dots) => change({ dots }))}
                    {toggle("s-sound", "volume", "Sounds", false, () => {}, true, "Coming soon")}
                </section>

                <h2 className={styles.h2}>Game</h2>
                <section className={styles.section}>
                    <div className={styles.field}>
                        <span className={styles.fieldLabel}>Default strength</span>
                        <Segmented
                            label="Default strength"
                            value={prefs.defaultStrength}
                            onChange={(defaultStrength) => change({ defaultStrength })}
                            options={STRENGTHS.map((x) => ({ value: x.id, label: x.label }))}
                        />
                    </div>
                </section>

                {!isAndroid() && (
                    <>
                        <h2 className={styles.h2}>App</h2>
                        <section className={styles.section}>
                            <InstallRow />
                        </section>
                    </>
                )}

                <h2 className={styles.h2}>Storage</h2>
                <section className={styles.section}>
                    <div className={styles.storage}>
                        <span className={styles.tick}>
                            <Icon name="check" size={18} />
                        </span>
                        <div className={styles.storageText}>
                            <span className={styles.storageTitle}>Games are saved on this device</span>
                            <span className={styles.storageSub}>
                                {count === null ? "…" : `${count} saved ${count === 1 ? "game" : "games"}.`} Nothing is uploaded.{" "}
                                {isAndroid() ? APP_NOTE : "Clearing your browser data removes them too."}
                            </span>
                        </div>
                    </div>
                    {confirming ? (
                        <div role="alertdialog" aria-label="Clear all games?" className={styles.field}>
                            <span className={styles.storageSub}>Delete all {count} saved games from this device? This can&apos;t be undone.</span>
                            <div style={{ display: "flex", gap: 8 }}>
                                <button type="button" className={styles.clear} style={{ flex: 1, color: "var(--text)" }} onClick={() => setConfirming(false)}>
                                    Cancel
                                </button>
                                <button
                                    type="button"
                                    className={styles.clear}
                                    style={{ flex: 1 }}
                                    onClick={async () => {
                                        await clearGames().catch(() => {});
                                        setCount(0);
                                        setConfirming(false);
                                    }}
                                >
                                    Delete all
                                </button>
                            </div>
                        </div>
                    ) : (
                        <button type="button" className={styles.clear} disabled={!count} onClick={() => setConfirming(true)}>
                            <Icon name="trash" size={18} />
                            Clear all games
                        </button>
                    )}
                </section>
            </PageMain>
        </AppShell>
    );
}
