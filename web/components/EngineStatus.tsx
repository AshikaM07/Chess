"use client";

import { useEffect, useState } from "react";
import { copyText } from "@/lib/share";
import Icon from "./Icon";
import Logo from "./Logo";
import { SavingForOffline } from "./PwaUi";
import styles from "./EngineStatus.module.css";

/**
 * The engine starting, or failing to (design canvas "Engine loading" /
 * "Engine error"). Loading shows only after 300 ms, so a quick start
 * doesn't flash a screen. No made-up progress: the bar is indeterminate.
 */
export default function EngineStatus({ state, detail }: { state: "loading" | "error"; detail?: string }) {
    const [late, setLate] = useState(false);
    const [copied, setCopied] = useState(false);
    useEffect(() => {
        if (state !== "loading") return;
        const t = setTimeout(() => setLate(true), 300);
        return () => clearTimeout(t);
    }, [state]);

    if (state === "loading") {
        if (!late) return null;
        return (
            <div className={styles.screen} role="status" aria-live="polite">
                <div className={styles.box}>
                    <div className={styles.pulse}>
                        <Logo size={72} />
                    </div>
                    <h1>Getting Ply ready</h1>
                    <p>Starting the engine on this device.</p>
                    <div className={styles.bar} role="progressbar" aria-label="Engine loading" />
                    <SavingForOffline />
                </div>
            </div>
        );
    }
    const details = `ENGINE_INIT_FAILED\n${detail ?? "unknown error"}\n${typeof navigator === "object" ? navigator.userAgent : ""}`;
    return (
        <div className={styles.screen} role="alert">
            <div className={styles.box}>
                <span className={styles.badge}>
                    <Icon name="cpu" size={34} />
                </span>
                <h1>Ply’s engine couldn’t start</h1>
                <p>Your browser didn’t let the engine run here. Reloading usually fixes it.</p>
                <div className={styles.code}>{`ENGINE_INIT_FAILED\n${detail ?? "unknown error"}`}</div>
                <div className={styles.buttons}>
                    <button type="button" className={styles.primary} onClick={() => window.location.reload()}>
                        <Icon name="refresh" size={20} />
                        Reload
                    </button>
                    <button
                        type="button"
                        onClick={async () => {
                            if (await copyText(details)) {
                                setCopied(true);
                                setTimeout(() => setCopied(false), 1500);
                            }
                        }}
                    >
                        <Icon name="copy" size={18} />
                        {copied ? "Copied" : "Copy details"}
                    </button>
                </div>
                <p className={styles.help}>
                    Still stuck? Update your browser, or <a href="https://github.com/AshikaM07/ply-chess-engine/issues">report it on GitHub</a>.
                </p>
            </div>
        </div>
    );
}
