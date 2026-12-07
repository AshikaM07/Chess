"use client";

import { useState, useSyncExternalStore } from "react";
import { getServerUpdate, getUpdate, subscribeUpdate } from "@/lib/native";
import Icon from "./Icon";
import styles from "./PwaUi.module.css";

// Home only: its own file, so Play (which imports PwaUi for the offline
// chip) doesn't carry it.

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
