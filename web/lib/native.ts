// The Android app's side of the page (DESIGN.md, "The Android app"). In the
// build made with NEXT_PUBLIC_PLY_TARGET=android, the page runs in the app's
// WebView and talks to Kotlin through one WebMessageListener object,
// window.PlyNative, which the app injects for its own origin only. Nothing
// here is chess: the engine's lines pass through unchanged.
//
// Messages are strings, the first word saying what they are:
//   page -> app   "uci <command>"            one UCI line for the engine
//                 "save <id> <json>"          Save as: {"name", "type", "text"}
//                 "hello"                     the page is listening (sent once)
//   app -> page   "uci <line>"                one line of engine output
//                 "engine-error <text>"       libply.so didn't load
//                 "saved <id> ok|cancelled|failed"
//                 "update <versionName>"      a newer Ply exists (the version check)

import type { WorkerLike } from "./ply-engine";

/** Saved and Settings, in the app: games live in the WebView's storage, which uninstalling deletes. */
export const APP_NOTE = "Saved games are stored in the app. Export them before uninstalling.";

/** True in the Android app's build. Next.js inlines the variable at build time. */
export function isAndroid(): boolean {
    return process.env.NEXT_PUBLIC_PLY_TARGET === "android";
}

/** The object androidx.webkit injects (a JsObject from addWebMessageListener). */
export interface NativePort {
    postMessage(message: string): void;
    addEventListener(type: "message", listener: (event: { data: unknown }) => void): void;
}

type Handler = (rest: string) => void;

let port: NativePort | null | undefined;
const handlers = new Map<string, Set<Handler>>();

function getPort(): NativePort | null {
    if (port !== undefined) return port;
    port = typeof window === "undefined" ? null : ((window as unknown as { PlyNative?: NativePort }).PlyNative ?? null);
    if (port) {
        port.addEventListener("message", (event) => {
            const data = String(event.data);
            const space = data.indexOf(" ");
            const kind = space < 0 ? data : data.slice(0, space);
            const rest = space < 0 ? "" : data.slice(space + 1);
            for (const fn of [...(handlers.get(kind) ?? [])]) fn(rest);
        });
        port.postMessage("hello");
    }
    return port;
}

/** Calls `fn` with the rest of every message of this kind; returns an unsubscribe function. */
export function onNative(kind: string, fn: Handler): () => void {
    getPort();
    if (!handlers.has(kind)) handlers.set(kind, new Set());
    handlers.get(kind)!.add(fn);
    return () => handlers.get(kind)?.delete(fn);
}

/** Sends one message to the app; false if there is no app (a browser). */
export function sendNative(message: string): boolean {
    const p = getPort();
    if (!p) return false;
    p.postMessage(message);
    return true;
}

/** For tests: forget the port and every handler. */
export function resetNativeForTests(): void {
    port = undefined;
    handlers.clear();
    update = null;
    updateHooked = false;
    updateListeners.clear();
}

/**
 * The engine through the app's bridge, behind the Web Worker interface
 * ply-engine.ts already speaks: one UCI line in, one line out per message.
 * The engine lives as long as the app, so "quit" becomes "stop" and
 * terminate() only stops listening.
 */
export class NativeWorker implements WorkerLike {
    private offs: (() => void)[] = [];
    private onError: ((event: { message?: string }) => void)[] = [];

    postMessage(message: string): void {
        // A page closing its engine (Play's or Analysis's cleanup) must not end
        // the app's: the next page uses the same one. It only stops the search.
        const line = message.trim() === "quit" ? "stop" : message;
        if (!sendNative(`uci ${line}`)) this.fail("the app's engine bridge is missing");
    }

    addEventListener(type: "message", listener: (event: { data: unknown }) => void): void;
    addEventListener(type: "error", listener: (event: { message?: string }) => void): void;
    addEventListener(type: "message" | "error", listener: (event: never) => void): void {
        if (type === "message") {
            this.offs.push(onNative("uci", (line) => (listener as (e: { data: unknown }) => void)({ data: line })));
        } else {
            const fn = listener as (e: { message?: string }) => void;
            this.onError.push(fn);
            this.offs.push(onNative("engine-error", (text) => fn({ message: text })));
        }
    }

    terminate(): void {
        for (const off of this.offs.splice(0)) off();
        this.onError = [];
    }

    private fail(message: string): void {
        // Asynchronously, as a worker's error event would arrive.
        const listeners = [...this.onError];
        setTimeout(() => listeners.forEach((fn) => fn({ message })), 0);
    }
}

let saveId = 0;

/** Android's Save as (the Storage Access Framework) for `text`. */
export function nativeSave(text: string, name: string, type: string): Promise<"ok" | "cancelled" | "failed"> {
    const id = String(++saveId);
    return new Promise((resolve) => {
        const off = onNative("saved", (rest) => {
            const [rid, result] = rest.split(" ");
            if (rid !== id) return;
            off();
            resolve(result === "ok" || result === "cancelled" ? result : "failed");
        });
        if (!sendNative(`save ${id} ${JSON.stringify({ name, type, text })}`)) {
            off();
            resolve("failed");
        }
    });
}

// The version check's answer: the app's Kotlin reads version.json once a day
// and sends "update <versionName>" when the site is newer than the app.
let update: string | null = null;
const updateListeners = new Set<() => void>();
let updateHooked = false;

function hookUpdate() {
    if (updateHooked) return;
    updateHooked = true;
    onNative("update", (version) => {
        update = version || "new";
        for (const l of updateListeners) l();
    });
}

export function subscribeUpdate(l: () => void): () => void {
    if (isAndroid()) hookUpdate();
    updateListeners.add(l);
    return () => updateListeners.delete(l);
}

/** The newer version's name, once the app has said there is one; else null. */
export const getUpdate = (): string | null => update;
export const getServerUpdate = (): string | null => null;
