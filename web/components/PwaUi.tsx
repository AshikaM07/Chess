"use client";

import { useEffect, useRef, useState, useSyncExternalStore } from "react";
import { getServerUpdate, getUpdate, isAndroid, subscribeUpdate } from "@/lib/native";
import { applyUpdate, promptInstall } from "@/lib/pwa";
import Icon from "./Icon";
import { usePwa } from "./Pwa";
import styles from "./PwaUi.module.css";

// The canvas's install, offline and update UI (Home, NavRail, Play; DESIGN.md
// Weeks 12-13). Each piece shows only what is true right now: "Works offline"
// once this version is cached whole, "Offline" when the browser says so.

const DISMISSED = "ply-install-dismissed";

/** Header chip: "Works offline" (cached) or "Offline" (no connection); nothing before the cache is ready. */
export function OfflineChip({ label = "Works offline", size = "md" }: { label?: string; size?: "sm" | "md" }) {
    const pwa = usePwa();
    if (!pwa.online)
        return (
            // Not a live region: Home's offline card announces it, and Play's status is its own.
            <span className={`${styles.chip} ${styles.chipOff} ${styles[size]}`}>
                <Icon name="wifioff" size={14} />
                Offline
            </span>
        );
    if (!pwa.offlineReady) return null;
    return (
        <span className={`${styles.chip} ${styles[size]}`}>
            <span className={styles.dot} aria-hidden="true" />
            {label}
        </span>
    );
}

/** The nav rail's "Offline ready" mark (desktop), once this version is cached whole. */
export function RailOfflineMark() {
    const pwa = usePwa();
    if (!pwa.offlineReady) return null;
    return (
        <div className={styles.rail} title="Works offline">
            <span className={styles.railBadge}>
                <Icon name="check" size={18} />
            </span>
            <span className={styles.railText}>
                Offline
                <br />
                ready
            </span>
        </div>
    );
}

/** "You're offline" (Home): Ply keeps working. */
export function OfflineCard({ wide }: { wide: boolean }) {
    const pwa = usePwa();
    if (pwa.online) return null;
    return (
        <div className={`${styles.card} ${wide ? styles.cardWide : ""}`} role="status">
            <span className={`${styles.cardIcon} ${styles.cardIconPlain}`}>
                <Icon name="wifioff" size={20} />
            </span>
            <div className={styles.cardText}>
                <span className={styles.cardTitle}>You&apos;re offline</span>
                <span className={styles.cardSub}>
                    {wide ? "Ply runs on this device, so play, analysis and saved games all keep working." : "Ply runs on this device, so nothing changes. Play on."}
                </span>
            </div>
        </div>
    );
}

/**
 * "Install Ply" (Home): the browser's own prompt on Android and desktop
 * Chrome/Edge; on iPhone and iPad, which have none, how to add it from
 * Safari's Share menu. Hidden once installed, offline, or dismissed.
 */
export function InstallCard({ wide }: { wide: boolean }) {
    const pwa = usePwa();
    // Read on the client only; during hydration the card renders nothing
    // anyway (the server's state has no install prompt), so no mismatch.
    const [dismissed, setDismissed] = useState(() => {
        try {
            return typeof window !== "undefined" && localStorage.getItem(DISMISSED) === "1";
        } catch {
            return false;
        }
    });
    const [howTo, setHowTo] = useState(false);
    if (dismissed || pwa.installed || !pwa.online || !(pwa.canPrompt || pwa.ios)) return null;
    const dismiss = () => {
        setDismissed(true);
        try {
            localStorage.setItem(DISMISSED, "1");
        } catch {
            // private mode: dismissed for this visit only
        }
    };
    const install = () => (pwa.canPrompt ? void promptInstall() : setHowTo(true));
    return (
        <>
            <div className={`${styles.card} ${styles.install} ${wide ? styles.cardWide : ""}`}>
                <span className={styles.cardIcon}>
                    <Icon name="download" size={20} />
                </span>
                {wide ? (
                    <>
                        <span className={styles.cardTitle}>Install Ply as an app</span>
                        <span className={`${styles.cardSub} ${styles.grow}`}>Opens in its own window, starts instantly and plays with no connection.</span>
                        <button type="button" className={styles.primary} onClick={install}>
                            Install app
                        </button>
                        <button type="button" className={styles.quiet} onClick={dismiss}>
                            Not now
                        </button>
                    </>
                ) : (
                    <>
                        <div className={`${styles.cardText} ${styles.grow}`}>
                            <span className={styles.cardTitle}>Install Ply</span>
                            <span className={styles.cardSub}>Add it to your home screen.</span>
                        </div>
                        <button type="button" className={styles.primary} onClick={install}>
                            Install
                        </button>
                        <button type="button" className={styles.close} aria-label="Dismiss" onClick={dismiss}>
                            <Icon name="close" size={18} />
                        </button>
                    </>
                )}
            </div>
            {howTo && <IosHowTo onClose={() => setHowTo(false)} />}
        </>
    );
}

/**
 * Settings' and About's "Install app" row (not on the canvas, which offers
 * install on Home only; added because Home's card, once dismissed, never
 * returns). Always shown: the browser's prompt where there is one, the Share
 * menu steps on iPhone and iPad, else where to look in the browser's menu,
 * and "Installed" once it is.
 */
export function InstallRow() {
    const pwa = usePwa();
    const [howTo, setHowTo] = useState(false);
    if (isAndroid()) return null; // already an app
    const title = pwa.installed ? "Installed on this device" : "Install Ply as an app";
    const sub = pwa.installed
        ? "Ply opens from your home screen or app list, and plays with no connection."
        : pwa.canPrompt || pwa.ios
          ? "Opens in its own window and plays with no connection."
          : "In your browser's menu, choose Install app or Add to Home screen.";
    return (
        <div className={styles.row}>
            <span className={`${styles.cardIcon} ${pwa.installed ? "" : styles.cardIconPlain}`}>
                <Icon name={pwa.installed ? "check" : "download"} size={20} />
            </span>
            <div className={styles.cardText}>
                <span className={styles.cardTitle}>{title}</span>
                <span className={styles.cardSub}>{sub}</span>
            </div>
            {!pwa.installed && pwa.canPrompt && (
                <button type="button" className={styles.primary} onClick={() => void promptInstall()}>
                    Install
                </button>
            )}
            {!pwa.installed && !pwa.canPrompt && pwa.ios && (
                <button type="button" className={styles.primary} onClick={() => setHowTo(true)}>
                    Show how
                </button>
            )}
            {howTo && <IosHowTo onClose={() => setHowTo(false)} />}
        </div>
    );
}

/** iPhone and iPad: no install prompt, so the steps (not on the canvas: iOS needs them). */
function IosHowTo({ onClose }: { onClose: () => void }) {
    const ok = useRef<HTMLButtonElement>(null);
    useEffect(() => ok.current?.focus(), []);
    return (
        <div className={styles.scrim} onClick={onClose} onKeyDown={(e) => e.key === "Escape" && onClose()}>
            <div role="dialog" aria-modal="true" aria-labelledby="ios-install" className={styles.dialog} onClick={(e) => e.stopPropagation()}>
                <h2 id="ios-install">Install Ply on this iPhone</h2>
                <ol>
                    <li>
                        Tap <strong>Share</strong> in Safari&apos;s toolbar.
                    </li>
                    <li>
                        Choose <strong>Add to Home Screen</strong>.
                    </li>
                    <li>
                        Tap <strong>Add</strong>. Ply opens from your home screen and works with no connection.
                    </li>
                </ol>
                <button type="button" ref={ok} className={styles.primary} onClick={onClose}>
                    Got it
                </button>
            </div>
        </div>
    );
}

/** "Update available" (Home): a new version is cached and waiting; Reload switches to it. */
export function UpdateToast({ wide }: { wide: boolean }) {
    const pwa = usePwa();
    const [later, setLater] = useState(false);
    if (!pwa.updateReady || later) return null;
    return (
        <div className={`${styles.toast} ${wide ? styles.toastWide : ""}`} role="status">
            <Icon name="refresh" size={wide ? 22 : 20} />
            <div className={styles.toastText}>
                <span className={styles.toastTitle}>Update available</span>
                <span className={styles.toastSub}>{wide ? "Reload to get the new version of Ply." : "A new version of Ply is ready."}</span>
            </div>
            <button type="button" className={styles.toastLater} onClick={() => setLater(true)}>
                Later
            </button>
            <button type="button" className={styles.toastReload} onClick={applyUpdate}>
                Reload
            </button>
        </div>
    );
}

/** The newer version's name once the Android app's version check found one; else null. */
export function useAppUpdate(): string | null {
    return useSyncExternalStore(subscribeUpdate, getUpdate, getServerUpdate);
}

/**
 * The Android app's update note (Home): text only, no download (DESIGN.md,
 * "Version check"; there is no public APK page).
 */
export function AppUpdateNote({ wide }: { wide: boolean }) {
    const update = useAppUpdate();
    const [later, setLater] = useState(false);
    if (!update || later) return null;
    return (
        <div className={`${styles.toast} ${wide ? styles.toastWide : ""}`} role="status">
            <Icon name="refresh" size={wide ? 22 : 20} />
            <div className={styles.toastText}>
                <span className={styles.toastTitle}>A newer Ply is available.</span>
                <span className={styles.toastSub}>Ask for the new version.</span>
            </div>
            <button type="button" className={styles.toastLater} onClick={() => setLater(true)}>
                Later
            </button>
        </div>
    );
}

/** The engine screen's "Saving it for offline use", while the first visit's cache fills. */
export function SavingForOffline() {
    const pwa = usePwa();
    if (!pwa.caching) return null;
    return <p className={styles.saving}>Saving it for offline use…</p>;
}
