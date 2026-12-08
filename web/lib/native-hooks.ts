// The Android app's React hooks (DESIGN.md, "The app itself"), apart from
// lib/native.ts because server components import that one (isAndroid). The
// website gets lib/native-hooks.web.ts instead (next.config.ts).
import { useEffect, useRef, useSyncExternalStore } from "react";
import { startClock, stopClock, type Clock } from "./clock";
import type { Side } from "./game";
import { getAway, getServerAway, subscribeAway } from "./native";

/** True while the app is in the background (Play and Analysis search nothing then). */
export function useAway(): boolean {
    return useSyncExternalStore(subscribeAway, getAway, getServerAway);
}

/** Play's clocks stop while the app is in the background, and start again on return (unless the game ended). */
export function usePausedClock(
    away: boolean,
    clockRef: { current: Clock | null },
    updateClock: (fn: (c: Clock | null) => Clock | null) => void,
    over: () => boolean,
): void {
    const paused = useRef<Side | null>(null);
    useEffect(() => {
        if (away) {
            const c = clockRef.current;
            if (!c?.running) return;
            paused.current = c.running;
            updateClock((x) => x && stopClock(x, performance.now()));
        } else if (paused.current) {
            const side = paused.current;
            paused.current = null;
            if (!over()) updateClock((x) => x && startClock(x, side, performance.now()));
        }
    }, [away, clockRef, updateClock, over]);
}
