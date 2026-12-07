"use client";

import { useEffect, useSyncExternalStore } from "react";
import { getPwa, getServerPwa, startPwa, subscribePwa, type PwaState } from "@/lib/pwa";

/** Starts the PWA side once (service worker, install prompt, online state). In the root layout. */
export function PwaBoot() {
    useEffect(() => startPwa(), []);
    return null;
}

/** The app's install, offline and update state (lib/pwa.ts). */
export function usePwa(): PwaState {
    return useSyncExternalStore(subscribePwa, getPwa, getServerPwa);
}
