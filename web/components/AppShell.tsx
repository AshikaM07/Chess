"use client";

import Link from "next/link";
import type { ReactNode } from "react";
import { useSyncExternalStore } from "react";
import Icon, { type IconName } from "./Icon";
import Logo from "./Logo";
import styles from "./ui.module.css";
import { RailOfflineMark } from "./PwaUi";

export type Section = "home" | "play" | "analysis" | "saved" | "settings" | "about";

const ITEMS: { id: Section; icon: IconName; label: string; href: string }[] = [
    { id: "play", icon: "play", label: "Play", href: "/play/" },
    { id: "analysis", icon: "analysis", label: "Analyse", href: "/analysis/" },
    { id: "saved", icon: "library", label: "Saved", href: "/saved/" },
    { id: "settings", icon: "settings", label: "Settings", href: "/settings/" },
    { id: "about", icon: "info", label: "About", href: "/about/" },
];

// Desktop gets the nav rail (design canvas "NavRail"); phones navigate from Home and Play's menu.
const WIDE = "(min-width: 1024px)";
const subscribe = (fn: () => void) => {
    const m = window.matchMedia?.(WIDE);
    m?.addEventListener("change", fn);
    return () => m?.removeEventListener("change", fn);
};
export const useWide = () => useSyncExternalStore(subscribe, () => window.matchMedia?.(WIDE).matches ?? false, () => false);

export function NavRail({ active }: { active: Section }) {
    return (
        <nav className={styles.rail} aria-label="Main">
            <Link href="/" aria-label="Ply home" className={styles.railLogo} aria-current={active === "home" ? "page" : undefined}>
                <Logo size={40} />
            </Link>
            {ITEMS.map((it) => (
                <Link key={it.id} href={it.href} className={styles.railItem} aria-current={it.id === active ? "page" : undefined}>
                    <Icon name={it.icon} size={22} />
                    {it.label}
                </Link>
            ))}
            <span className={styles.railSpacer} />
            <RailOfflineMark />
        </nav>
    );
}

/** Every page's frame: the nav rail beside it on desktop, nothing extra on a phone. */
export default function AppShell({ active, children }: { active: Section; children: ReactNode }) {
    const wide = useWide();
    if (!wide) return <>{children}</>;
    return (
        <div className={styles.shell} data-v="p3bd25b741888">
            <NavRail active={active} />
            <div className={styles.shellMain}>{children}</div>
        </div>
    );
}

export const NAV_ITEMS = ITEMS;
