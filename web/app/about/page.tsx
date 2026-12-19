import type { Metadata } from "next";
import Link from "next/link";
import AppShell from "@/components/AppShell";
import PageMain from "@/components/PageMain";
import Icon from "@/components/Icon";
import Logo from "@/components/Logo";
import { InstallRow } from "@/components/PwaUi";
import { isAndroid } from "@/lib/native";
import { NET_NAME } from "@/lib/net";
import styles from "./about.module.css";

export const metadata: Metadata = { title: "About · Ply" };

const POINTS = isAndroid()
    ? [
          "The engine is compiled for this phone and searches in the background, on its own thread.",
          "Ply works with no connection at all.",
          "Your games stay in the app. No account, no tracking.",
      ]
    : [
          "The engine is compiled to WebAssembly and searches in a background worker on this device.",
          "Once installed, Ply works with no connection at all.",
          "Your games stay in this browser. No account, no tracking.",
      ];

// Credits and licences (design canvas "About"). Ply itself is not
// open source (LICENSE at the repository root); third parties keep theirs.
const COPYRIGHT = "Copyright (c) 2026 Ashika Maji. All rights reserved.";
const CREDITS: [string, string][] = [
    ["Engine and app", "Ashika Maji"],
    // The evaluation network, by file name: a new net is a new name (DESIGN.md, "The net on the website").
    ["Evaluation network", NET_NAME.replace(/\.nnue$/, "")],
    ["Ply engine and app licence", "All rights reserved"],
    ["Pieces and icons", "Original, made for Ply"],
    ["Inter", "SIL Open Font License 1.1"],
    ["JetBrains Mono", "SIL Open Font License 1.1"],
    ["React, Next.js", "MIT License"],
];

export default function About() {
    const version = process.env.NEXT_PUBLIC_PLY_VERSION ?? "0";
    const build = process.env.NEXT_PUBLIC_PLY_BUILD ?? "local";
    return (
        <AppShell active="about">
        <PageMain className={styles.page}>
            <header className={styles.header}>
                <Link href="/" aria-label="Back to the game" className={styles.back}>
                    <Icon name="chevL" />
                </Link>
                <h1 className={styles.title}>About</h1>
            </header>

            <div className={styles.intro}>
                <div className={styles.brand}>
                    <span className={styles.logo}>
                        <Logo size={44} />
                        <span className={styles.wordmark}>Ply</span>
                    </span>
                    <span className={styles.version}>
                        v{version} · {build}
                    </span>
                </div>
                <p className={styles.lead}>
                    Ply is a chess engine you play against in your browser. While it thinks, it shows you its evaluation, its best line and how
                    deep it is searching.
                </p>
            </div>

            <section className={`${styles.card} ${styles.rating}`}>
                <span className={styles.badge}>
                    <Icon name="cpu" size={22} />
                </span>
                <div>
                    <span className={styles.ratingValue}>≈ 2560</span>
                    <span className={styles.note}>
                        An estimate on the CCRL Blitz scale for Max, from a gauntlet run on a laptop. Phones are slower, so Ply plays weaker on
                        them. Lower levels hold back on purpose.
                    </span>
                </div>
            </section>

            <section className={styles.card} aria-labelledby="offline">
                <h2 id="offline" className={styles.cardTitle}>
                    Runs fully on your device, no server
                </h2>
                {POINTS.map((p) => (
                    <div key={p} className={styles.point}>
                        <span className={styles.tick}>
                            <Icon name="check" size={16} />
                        </span>
                        {p}
                    </div>
                ))}
                <InstallRow />
            </section>

            <a className={`${styles.card} ${styles.source}`} href="https://github.com/AshikaM07/Chess">
                <Icon name="code" size={20} />
                <span className={styles.sourceText}>
                    <span className={styles.sourceTitle}>Source on GitHub</span>
                    <span className={styles.mono}>github.com/AshikaM07/Chess</span>
                </span>
                <Icon name="chevR" size={20} />
            </a>

            <section className={styles.credits} aria-labelledby="credits">
                <h2 id="credits" className={styles.creditsTitle}>
                    Credits &amp; licences
                </h2>
                {CREDITS.map(([a, b]) => (
                    <div key={a} className={styles.credit}>
                        <span>{a}</span>
                        <span className={styles.creditValue}>{b}</span>
                    </div>
                ))}
                <p className={styles.notice}>
                    {COPYRIGHT} The name &ldquo;Ply&rdquo; and the Ply logo are not licensed for reuse.
                </p>
            </section>
        </PageMain>
        </AppShell>
    );
}
