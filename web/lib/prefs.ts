// The Settings screen's choices (design canvas "Settings"), kept on the
// device in the store's kv and applied as data attributes on <html> (the
// CSS reads them), so they hold on every page.
import type { Strength } from "./strength";
import { kvGet, kvSet } from "./store";

export type Theme = "dark" | "light" | "system";
export type BoardTheme = "sage" | "walnut" | "slate" | "sand";

export interface Prefs {
    theme: Theme;
    board: BoardTheme;
    coords: boolean;
    dots: boolean;
    defaultStrength: Strength;
}

export const DEFAULT_PREFS: Prefs = { theme: "system", board: "sage", coords: true, dots: true, defaultStrength: "medium" };

export const BOARD_THEMES: { id: BoardTheme; label: string; light: string; dark: string }[] = [
    { id: "sage", label: "Sage", light: "#E6E1CF", dark: "#7F9C7C" },
    { id: "walnut", label: "Walnut", light: "#EAD9BC", dark: "#A9805C" },
    { id: "slate", label: "Slate", light: "#DCE1E6", dark: "#7D8C9C" },
    { id: "sand", label: "Sand", light: "#F0E8D6", dark: "#C4AA7C" },
];

const KEY = "prefs";

export async function loadPrefs(): Promise<Prefs> {
    return { ...DEFAULT_PREFS, ...((await kvGet<Partial<Prefs>>(KEY)) ?? {}) };
}

export async function savePrefs(p: Prefs): Promise<void> {
    applyPrefs(p);
    // A copy in localStorage for the tiny script in <head> that applies the
    // theme before the first paint (IndexedDB is asynchronous).
    try {
        localStorage.setItem("ply.prefs", JSON.stringify(p));
    } catch {
        // private mode: the choices still apply on this page
    }
    await kvSet(KEY, p);
}

/** Runs in <head> before the page paints: the theme and board choices from localStorage, so there's no flash. */
export const PREFS_BOOT_SCRIPT =
    'try{var p=JSON.parse(localStorage.getItem("ply.prefs")||"{}"),e=document.documentElement;' +
    'if(p.theme)e.dataset.theme=p.theme;if(p.board)e.dataset.board=p.board;' +
    'if(p.coords===false)e.dataset.coords="false";if(p.dots===false)e.dataset.dots="false"}catch(x){}';

/** Puts the choices on <html> for the CSS: data-theme, data-board, data-coords, data-dots. */
export function applyPrefs(p: Prefs): void {
    const el = document.documentElement;
    el.dataset.theme = p.theme;
    el.dataset.board = p.board;
    el.dataset.coords = String(p.coords);
    el.dataset.dots = String(p.dots);
}
