// Saved games on this device: IndexedDB through a small wrapper of our
// own (DESIGN.md, Weeks 8-9; no library). Asynchronous, so a save never
// blocks the page; far more room than localStorage; records sorted by date.
//
// Database "ply", version 1:
//   games  saved games (key "id", index "savedAt")
//   kv     small values by key (the game in progress, settings)

export type YourResult = "win" | "loss" | "draw";

export interface SavedGame {
    id: string;
    /** ms since 1970 */
    savedAt: number;
    pgn: string;
    /** "1-0", "0-1", "1/2-1/2" */
    result: string;
    /** How it ended: checkmate, resignation, timeout, stalemate, repetition, fifty, insufficient. */
    reason: string;
    /** From your side of the board. */
    yours: YourResult;
    humanSide: "white" | "black";
    /** "Medium" */
    strength: string;
    /** "3+2", or null for time per move */
    clock: string | null;
    plies: number;
    finalFen: string;
}

const DB_NAME = "ply";
const DB_VERSION = 1;
let dbPromise: Promise<IDBDatabase> | null = null;

function openDb(): Promise<IDBDatabase> {
    if (!dbPromise) {
        dbPromise = new Promise((resolve, reject) => {
            const req = indexedDB.open(DB_NAME, DB_VERSION);
            req.onupgradeneeded = () => {
                const db = req.result;
                if (!db.objectStoreNames.contains("games")) db.createObjectStore("games", { keyPath: "id" }).createIndex("savedAt", "savedAt");
                if (!db.objectStoreNames.contains("kv")) db.createObjectStore("kv");
            };
            req.onsuccess = () => resolve(req.result);
            req.onerror = () => reject(req.error);
            req.onblocked = () => reject(new Error("the saved-games database is open in an older tab"));
        });
        dbPromise.catch(() => (dbPromise = null));
    }
    return dbPromise;
}

/** Runs `fn` on a store in a transaction and resolves when the transaction completes. */
async function run<T>(store: "games" | "kv", mode: IDBTransactionMode, fn: (s: IDBObjectStore) => IDBRequest<T> | void): Promise<T> {
    const db = await openDb();
    return new Promise((resolve, reject) => {
        const tx = db.transaction(store, mode);
        const req = fn(tx.objectStore(store));
        tx.oncomplete = () => resolve(req ? req.result : (undefined as T));
        tx.onerror = () => reject(tx.error);
        tx.onabort = () => reject(tx.error ?? new Error("transaction aborted"));
    });
}

export const newGameId = (now = Date.now()): string => `${now.toString(36).padStart(9, "0")}-${Math.random().toString(36).slice(2, 8)}`;

export async function saveGame(g: SavedGame): Promise<void> {
    await run("games", "readwrite", (s) => s.put(g));
    void persistOnce();
}

export const getGame = (id: string): Promise<SavedGame | undefined> => run("games", "readonly", (s) => s.get(id));

export const deleteGame = (id: string): Promise<void> => run("games", "readwrite", (s) => void s.delete(id));

export const clearGames = (): Promise<void> => run("games", "readwrite", (s) => void s.clear());

export const countGames = (): Promise<number> => run("games", "readonly", (s) => s.count());

/** All saved games, newest first. */
export async function listGames(): Promise<SavedGame[]> {
    const all = await run<SavedGame[]>("games", "readonly", (s) => s.index("savedAt").getAll());
    return all.reverse();
}

export const kvGet = <T>(key: string): Promise<T | undefined> => run("kv", "readonly", (s) => s.get(key));
export const kvSet = (key: string, value: unknown): Promise<void> => run("kv", "readwrite", (s) => void s.put(value, key));
export const kvDelete = (key: string): Promise<void> => run("kv", "readwrite", (s) => void s.delete(key));

let persistAsked = false;
/**
 * Asks the browser once to keep this site's storage when space runs low
 * (navigator.storage.persist). The answer is remembered in kv
 * "storagePersisted"; a refusal changes nothing else.
 */
export async function persistOnce(): Promise<boolean | null> {
    if (persistAsked) return null;
    persistAsked = true;
    try {
        if (!navigator.storage?.persist) return null;
        const granted = (await navigator.storage.persisted?.()) || (await navigator.storage.persist());
        await kvSet("storagePersisted", granted);
        return granted;
    } catch {
        return null;
    }
}

/** For tests: forget the open connection (the next call opens the database again). */
export function resetStoreForTests(): void {
    dbPromise = null;
    persistAsked = false;
}
