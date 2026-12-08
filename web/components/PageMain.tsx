"use client";

import { useSyncExternalStore, type ReactNode } from "react";
import ui from "./ui.module.css";

const noSubscribe = () => () => {};

/** False in the server's HTML and while React hydrates it; true once React runs the page. */
export function useHydrated(): boolean {
    return useSyncExternalStore(noSubscribe, () => true, () => false);
}

/**
 * A page's <main> (the user's rule, 2026-12-08: nothing looks tappable
 * before it works). The page's HTML shows before React runs it, and some
 * pages load saved data or the engine first. Until both are done every
 * button, input and select inside is disabled (a disabled fieldset) and
 * looks it; links work without React and stay as they are.
 * `data-ready="true"` marks the page ready: tests wait for it.
 */
export default function PageMain({ ready = true, className, children }: { ready?: boolean; className?: string; children: ReactNode }) {
    const ok = useHydrated() && ready;
    return (
        <main className={className} data-ready={ok ? "true" : "false"}>
            <fieldset className={ui.pageControls} disabled={!ok}>
                {children}
            </fieldset>
        </main>
    );
}
