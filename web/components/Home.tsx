"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useState } from "react";
import { displayFen, type Side } from "@/lib/game";
import { TIME_CONTROLS } from "@/lib/clock";
import { canContinue, continueText, loadCurrent, requestNewGame, type CurrentGame } from "@/lib/session";
import { DEFAULT_SETTINGS, STRENGTHS, strengthLabel, type GameSettings, type Strength } from "@/lib/strength";
import { loadPrefs } from "@/lib/prefs";
import PageMain from "./PageMain";
import AppShell, { useWide } from "./AppShell";
import Icon, { type IconName } from "./Icon";
import Logo from "./Logo";
import MiniBoard from "./MiniBoard";
import { AppUpdateNote } from "@/components/AppUpdate";
import { InstallCard, OfflineCard, OfflineChip, UpdateToast } from "./PwaUi";
import Segmented from "./Segmented";
import styles from "./Home.module.css";
import ui from "./ui.module.css";

const LINKS: { icon: IconName; label: string; href: string }[] = [
    { icon: "library", label: "Saved games", href: "/saved/" },
    { icon: "analysis", label: "Analyse a game", href: "/analysis/" },
    { icon: "settings", label: "Settings", href: "/settings/" },
    { icon: "info", label: "About", href: "/about/" },
];

/** Home and New game (design canvas "Home"). */
export default function Home() {
    const router = useRouter();
    const wide = useWide();
    const [current, setCurrent] = useState<CurrentGame | undefined>(undefined);
    const [side, setSide] = useState<Side | "random">("white");
    const [settings, setSettings] = useState<GameSettings>(DEFAULT_SETTINGS);
    // Ready once the game in progress and the default strength are read:
    // Start game before then would start at the wrong strength.
    const [loaded, setLoaded] = useState(false);

    useEffect(() => {
        let live = true;
        const game = loadCurrent()
            .then((c) => live && setCurrent(c))
            .catch(() => {});
        const prefs = loadPrefs()
            .then((p) => live && setSettings((s) => ({ ...s, strength: p.defaultStrength })))
            .catch(() => {});
        void Promise.all([game, prefs]).then(() => live && setLoaded(true));
        return () => {
            live = false;
        };
    }, []);

    const start = async () => {
        await requestNewGame({ side, settings }).catch(() => {});
        router.push("/play/");
    };

    const cont = canContinue(current) ? current : null;
    const continueCard = cont && (
        <Link href="/play/" className={styles.continue}>
            <MiniBoard fen={displayFen(cont.game)} size={wide ? 168 : 76} orientation={cont.game.humanSide} lastMove={cont.game.moves.at(-1) ?? null} />
            <div className={styles.continueText}>
                <span className={styles.kicker}>Continue game</span>
                <span className={styles.continueTitle}>You vs Ply · {strengthLabel(cont.settings.strength)}</span>
                <span className={styles.continueSub}>{continueText(cont)}</span>
            </div>
            <span className={styles.chev}>
                <Icon name="chevR" size={20} />
            </span>
        </Link>
    );

    const newGame = (
        <section className={styles.newGame} aria-labelledby="new-game">
            <h2 id="new-game">New game</h2>
            <div className={styles.field}>
                <span className={styles.fieldLabel}>Play as</span>
                <Segmented
                    label="Play as"
                    value={side}
                    onChange={setSide}
                    options={[
                        { value: "white", label: <><span className={ui.dotWhite} />White</> },
                        { value: "black", label: <><span className={ui.dotBlack} />Black</> },
                        { value: "random", label: <><Icon name="shuffle" size={14} />Random</> },
                    ]}
                />
            </div>
            <div className={styles.field}>
                <span className={styles.fieldLabel}>Engine strength</span>
                <Segmented
                    label="Engine strength"
                    value={settings.strength}
                    onChange={(v: Strength) => setSettings((s) => ({ ...s, strength: v }))}
                    options={STRENGTHS.map((x) => ({ value: x.id, label: x.label }))}
                />
            </div>
            <div className={styles.field}>
                <span className={styles.fieldLabel}>Clock</span>
                <Segmented
                    label="Clock"
                    value={settings.clock ?? "off"}
                    onChange={(v) => setSettings((s) => ({ ...s, clock: v === "off" ? null : v }))}
                    options={[{ value: "off", label: "Off" }, ...TIME_CONTROLS.map((t) => ({ value: t.id, label: t.label }))]}
                />
            </div>
            {!settings.clock && (
                <div className={styles.field}>
                    <div className={styles.sliderHead}>
                        <label htmlFor="time-per-move" className={styles.fieldLabel}>
                            or time per move
                        </label>
                        <span className={styles.sliderValue}>{settings.moveTimeMs / 1000} s</span>
                    </div>
                    <input
                        id="time-per-move"
                        className={styles.slider}
                        type="range"
                        min={500}
                        max={5000}
                        step={500}
                        value={settings.moveTimeMs}
                        onChange={(e) => setSettings((s) => ({ ...s, moveTimeMs: Number(e.target.value) }))}
                    />
                    <div className={styles.sliderEnds} aria-hidden="true">
                        <span>0.5 s</span>
                        <span>5 s</span>
                    </div>
                </div>
            )}
            <div className={styles.human}>
                <div className={styles.humanText}>
                    <span className={styles.humanTitle}>Play like a human</span>
                    <span className={styles.humanSub}>rating 1200 ··· 2200</span>
                </div>
                <span className={ui.soon}>Coming soon</span>
            </div>
            <button type="button" className={ui.primaryButton} onClick={start}>
                <Icon name="play" size={20} />
                Start game
            </button>
        </section>
    );

    const links = (
        <nav aria-label="More" className={styles.links}>
            {LINKS.map((l) => (
                <Link key={l.href} href={l.href} className={styles.link}>
                    <span className={styles.linkIcon}>
                        <Icon name={l.icon} size={18} />
                    </span>
                    {l.label}
                </Link>
            ))}
        </nav>
    );

    if (wide) {
        return (
            <AppShell active="home">
                <PageMain className={styles.wide} ready={loaded}>
                    <div className={styles.banners}>
                        <InstallCard wide />
                        <OfflineCard wide />
                    </div>
                    <div className={styles.wideLeft}>
                        <div className={styles.hero}>
                            <h1>Play Ply.</h1>
                            <p>A chess engine that runs entirely on your device, offline, and shows you what it is thinking while it plays.</p>
                            <div className={styles.chips}>
                                <OfflineChip />
                                <span className={styles.chip}>No account, no server</span>
                            </div>
                        </div>
                        {continueCard}
                        {links}
                    </div>
                    {newGame}
                </PageMain>
                <UpdateToast wide />
                <AppUpdateNote wide />
            </AppShell>
        );
    }
    return (
        <PageMain className={styles.page} ready={loaded}>
            <h1 className={ui.visuallyHidden}>Play Ply.</h1>
            <header className={styles.header}>
                <Link href="/" className={styles.wordmark} aria-label="Ply home">
                    <Logo size={30} />
                    Ply
                </Link>
                <span className={styles.spacer} />
                <OfflineChip />
                <Link href="/settings/" aria-label="Settings" className={ui.iconButton}>
                    <Icon name="settings" />
                </Link>
            </header>
            <InstallCard wide={false} />
            <OfflineCard wide={false} />
            {continueCard}
            {newGame}
            {links}
            <UpdateToast wide={false} />
            <AppUpdateNote wide={false} />
        </PageMain>
    );
}
