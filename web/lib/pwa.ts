// The app side of the PWA (DESIGN.md, Weeks 12-13): registers the service
// worker (public/sw.js) and keeps the state the canvas's install, offline and
// update UI shows. One store for the whole page; components read it with
// usePwa() (components/Pwa.tsx).
import { connectNative, isAndroid } from "@/lib/native";

export interface PwaState {
    /** The browser says it's online (navigator.onLine; "offline" is reliable, "online" only means "maybe"). */
    online: boolean;
    /** The first visit's cache is still filling ("Saving it for offline use"). */
    caching: boolean;
    /** This version is cached whole: Ply works offline. */
    offlineReady: boolean;
    /** A new version is cached and waiting for Reload ("Update available"). */
    updateReady: boolean;
    /** The browser offered its install prompt (Android and desktop Chrome/Edge). */
    canPrompt: boolean;
    /** Running as the installed app (or already installed from this page). */
    installed: boolean;
    /** iPhone or iPad: no install prompt; Share → Add to Home Screen. */
    ios: boolean;
}

/** The beforeinstallprompt event (Chromium only; not in TypeScript's DOM types). */
interface InstallPromptEvent extends Event {
    prompt(): Promise<void>;
    userChoice: Promise<{ outcome: "accepted" | "dismissed" }>;
}

const SERVER: PwaState = { online: true, caching: false, offlineReady: false, updateReady: false, canPrompt: false, installed: false, ios: false };
let state: PwaState = SERVER;
const listeners = new Set<() => void>();
let promptEvent: InstallPromptEvent | null = null;
let registration: ServiceWorkerRegistration | null = null;
let started = false;
let reloading = false;

function set(patch: Partial<PwaState>) {
    const next = { ...state, ...patch };
    if ((Object.keys(patch) as (keyof PwaState)[]).every((k) => next[k] === state[k])) return;
    state = next;
    for (const l of listeners) l();
}

export const getPwa = (): PwaState => state;
export const getServerPwa = (): PwaState => SERVER;
export function subscribePwa(l: () => void): () => void {
    listeners.add(l);
    return () => listeners.delete(l);
}

function isIos(): boolean {
    const ua = navigator.userAgent;
    // iPadOS reports itself as a Mac; a Mac with a touch screen is an iPad.
    return /iPhone|iPad|iPod/.test(ua) || (/Macintosh/.test(ua) && navigator.maxTouchPoints > 1);
}

function isStandalone(): boolean {
    return window.matchMedia?.("(display-mode: standalone)").matches || (navigator as Navigator & { standalone?: boolean }).standalone === true;
}

/** Watches a registration's workers; called on start and whenever one changes. */
function track(reg: ServiceWorkerRegistration) {
    const controlled = !!navigator.serviceWorker.controller;
    // A worker waiting while another controls the page: a new version.
    set({
        updateReady: !!reg.waiting && controlled,
        caching: !!reg.installing && !controlled && !reg.active,
        offlineReady: !!reg.active,
    });
}

// The worker's first install downloads the whole app (the engine included)
// while the page may still be loading its own engine: on a slow phone that
// cost ~10% of the time to "Your move." So it registers only once the page
// is quiet: after load, when the browser is idle, and after any engine this
// page is starting (Play, Analysis) is ready (at most 20 s of waiting).
const holds = new Set<Promise<void>>();

/** Delays the service worker's registration until `p` settles (an engine starting); returns `p`. */
export function holdRegistration<T>(p: Promise<T>): Promise<T> {
    const q: Promise<void> = p.then(
        () => undefined,
        () => undefined,
    );
    holds.add(q);
    void q.then(() => holds.delete(q));
    return p;
}

async function quiet(): Promise<void> {
    if (document.readyState !== "complete") await new Promise((r) => window.addEventListener("load", r, { once: true }));
    const idle = () =>
        new Promise<void>((r) => ("requestIdleCallback" in window ? window.requestIdleCallback(() => r(), { timeout: 3000 }) : setTimeout(r, 300)));
    await idle();
    const cap = new Promise<void>((r) => setTimeout(r, 20_000));
    while (holds.size) {
        const done = await Promise.race([Promise.all([...holds]).then(() => true), cap.then(() => false)]);
        if (!done) break;
    }
    await idle();
}

/** Starts once per page: listens, and registers the worker once the page is quiet. Production builds only. */
export function startPwa(): void {
    if (started || typeof window === "undefined") return;
    started = true;
    // The Android app: no service worker, install, offline or update UI (the
    // app is offline from its first launch, and updates come as a new APK);
    // only the connection to the app, so the system bars follow the theme.
    if (isAndroid()) return connectNative();
    set({ online: navigator.onLine, installed: isStandalone(), ios: isIos() });
    window.addEventListener("online", () => set({ online: true }));
    window.addEventListener("offline", () => set({ online: false }));
    window.addEventListener("beforeinstallprompt", (e) => {
        e.preventDefault(); // shown by the canvas's own Install button instead
        promptEvent = e as InstallPromptEvent;
        set({ canPrompt: true });
    });
    window.addEventListener("appinstalled", () => {
        promptEvent = null;
        set({ canPrompt: false, installed: true });
    });

    if (process.env.NODE_ENV !== "production" || !("serviceWorker" in navigator)) return;
    navigator.serviceWorker.addEventListener("controllerchange", () => {
        // After "Reload": the new version took over; load the page from it.
        if (reloading) window.location.reload();
    });
    void quiet()
        .then(() => navigator.serviceWorker.register("/sw.js", { scope: "/", updateViaCache: "none" }))
        .then((reg) => {
            registration = reg;
            track(reg);
            reg.addEventListener("updatefound", () => {
                track(reg);
                reg.installing?.addEventListener("statechange", () => track(reg));
            });
            reg.installing?.addEventListener("statechange", () => track(reg));
            // Look for a new version when the app comes back to the front.
            document.addEventListener("visibilitychange", () => {
                if (document.visibilityState === "visible") void reg.update().catch(() => {});
            });
        })
        .catch(() => {
            // No offline mode (e.g. a private window that refuses storage); the app still works online.
        });
    void navigator.serviceWorker.ready.then((reg) => track(reg));
}

/** "Reload" on "Update available": the waiting version takes over, then the page reloads. */
export function applyUpdate(): void {
    const waiting = registration?.waiting;
    if (!waiting) return window.location.reload();
    reloading = true;
    waiting.postMessage("skip-waiting");
}

/** "Install": the browser's own prompt (Android and desktop Chrome/Edge). */
export async function promptInstall(): Promise<boolean> {
    const e = promptEvent;
    if (!e) return false;
    promptEvent = null;
    set({ canPrompt: false });
    await e.prompt();
    const { outcome } = await e.userChoice;
    if (outcome === "accepted") set({ installed: true });
    return outcome === "accepted";
}
