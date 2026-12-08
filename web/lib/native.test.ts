// @vitest-environment jsdom
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { PlyEngine } from "./ply-engine";
import {
    connectNative,
    getAway,
    getUpdate,
    isAndroid,
    nativeSave,
    NativeWorker,
    onNative,
    pauseCount,
    resetNativeForTests,
    subscribeAway,
    subscribeUpdate,
    type NativePort,
} from "./native";
import { downloadText } from "./share";

/** The object the Android app injects, with what the page sent (theme reports apart) and a way to answer. */
function fakePort() {
    const sent: string[] = [];
    const themes: string[] = [];
    const listeners: ((e: { data: unknown }) => void)[] = [];
    const port: NativePort = {
        postMessage: (m) => (m.startsWith("theme ") ? themes : sent).push(m),
        addEventListener: (_type, fn) => listeners.push(fn),
    };
    (window as unknown as { PlyNative?: NativePort }).PlyNative = port;
    return { sent, themes, reply: (data: string) => listeners.forEach((fn) => fn({ data })) };
}

beforeEach(() => {
    resetNativeForTests();
    vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "android");
});
afterEach(() => {
    delete (window as unknown as { PlyNative?: NativePort }).PlyNative;
    delete document.documentElement.dataset.theme;
    vi.unstubAllEnvs();
});

describe("the Android bridge (lib/native.ts)", () => {
    it("isAndroid follows NEXT_PUBLIC_PLY_TARGET", () => {
        expect(isAndroid()).toBe(true);
        vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "");
        expect(isAndroid()).toBe(false);
    });

    it("says hello once, and routes messages by their first word", () => {
        const app = fakePort();
        const got: string[] = [];
        onNative("uci", (rest) => got.push(`uci:${rest}`));
        onNative("update", (rest) => got.push(`update:${rest}`));
        onNative("uci", () => got.push("second uci listener"));
        app.reply("uci info depth 1 score cp 20 pv e2e4");
        app.reply("update 0.3.1 (abc1234)");
        app.reply("unknown thing");
        expect(app.sent).toEqual(["hello"]);
        expect(got).toEqual(["uci:info depth 1 score cp 20 pv e2e4", "second uci listener", "update:0.3.1 (abc1234)"]);
    });

    it("PlyEngine runs over NativeWorker: commands go out as 'uci <line>', lines come back in order", async () => {
        const app = fakePort();
        const engine = new PlyEngine(new NativeWorker());
        const init = engine.init(1000);
        expect(app.sent).toEqual(["hello", "uci uci"]);
        app.reply("uci id name Ply");
        app.reply("uci id author Ashika Maji");
        app.reply("uci option name Hash type spin default 32 min 1 max 256");
        app.reply("uci uciok");
        const id = await init;
        expect(id.name).toBe("Ply");
        expect(id.options).toEqual(["option name Hash type spin default 32 min 1 max 256"]);

        engine.position("startpos", ["e2e4"]);
        const bm = engine.go("movetime 100");
        const legal = engine.legalMoves();
        app.reply("uci info depth 1 score cp 20 nodes 21 time 0 hashfull 0 pv e7e5");
        app.reply("uci legalmoves status ongoing check no fen rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1 moves e7e5");
        app.reply("uci bestmove e7e5");
        expect(await bm).toEqual({ move: "e7e5" });
        expect((await legal).moves).toEqual(["e7e5"]);
        expect(app.sent.slice(2)).toEqual(["uci position startpos moves e2e4", "uci go movetime 100", "uci legalmoves"]);
    });

    it("engine-error (libply.so didn't load) fails the engine: the error screen shows it", async () => {
        const app = fakePort();
        const engine = new PlyEngine(new NativeWorker());
        const init = engine.init(1000);
        app.reply("engine-error dlopen failed: libply.so not found");
        await expect(init).rejects.toThrow(/dlopen failed: libply.so not found/);
        expect(engine.error?.message).toMatch(/libply.so/);
    });

    it("without the app's bridge the engine fails instead of waiting forever", async () => {
        const engine = new PlyEngine(new NativeWorker());
        await expect(engine.init(5000)).rejects.toThrow(/bridge is missing/);
    });

    it("quit stops the search and stops listening, but leaves the app's engine running", async () => {
        const app = fakePort();
        const engine = new PlyEngine(new NativeWorker());
        const lines: string[] = [];
        engine.onLine((l) => lines.push(l));
        app.reply("uci readyok");
        engine.quit();
        app.reply("uci readyok");
        expect(lines).toEqual(["readyok"]);
        // The app's engine outlives the page: quit only stops the search.
        expect(app.sent.at(-1)).toBe("uci stop");
    });

    it("Save as: sends the file as JSON and resolves with the app's answer for that save only", async () => {
        const app = fakePort();
        const first = nativeSave("1. e4 *", "ply.pgn", "application/x-chess-pgn");
        const second = nativeSave("1. d4 *", "two.pgn", "application/x-chess-pgn");
        const [, msg1, msg2] = app.sent;
        const id1 = msg1!.split(" ")[1]!;
        const id2 = msg2!.split(" ")[1]!;
        expect(JSON.parse(msg1!.split(" ").slice(2).join(" "))).toEqual({ name: "ply.pgn", type: "application/x-chess-pgn", text: "1. e4 *" });
        app.reply(`saved ${id2} cancelled`);
        app.reply(`saved ${id1} ok`);
        expect(await first).toBe("ok");
        expect(await second).toBe("cancelled");
    });

    it("downloadText in the app goes to Save as, not a browser download", () => {
        const app = fakePort();
        const click = vi.spyOn(HTMLAnchorElement.prototype, "click");
        downloadText("1. e4 *", "game.pgn");
        expect(click).not.toHaveBeenCalled();
        expect(app.sent[1]).toMatch(/^save \d+ \{"name":"game.pgn"/);
        click.mockRestore();
    });

    it("the version check's update reaches subscribers", () => {
        const app = fakePort();
        let calls = 0;
        subscribeUpdate(() => calls++);
        expect(getUpdate()).toBeNull();
        app.reply("update 0.3.1 (abc1234)");
        expect(getUpdate()).toBe("0.3.1 (abc1234)");
        expect(calls).toBe(1);
    });

    it("reports the theme shown after hello, and each change of it (the system bars follow it)", async () => {
        const app = fakePort();
        document.documentElement.dataset.theme = "light";
        connectNative();
        expect(app.sent).toEqual(["hello"]);
        expect(app.themes).toEqual(["theme light"]);
        document.documentElement.dataset.theme = "dark";
        await new Promise((r) => setTimeout(r, 0));  // MutationObserver
        document.documentElement.dataset.theme = "dark";
        await new Promise((r) => setTimeout(r, 0));
        // "system" with no light preference (jsdom has no matchMedia) is dark: no new report.
        document.documentElement.dataset.theme = "system";
        await new Promise((r) => setTimeout(r, 0));
        expect(app.themes).toEqual(["theme light", "theme dark"]);
    });

    it("pause and resume: the away state, and a count of pauses read when a bestmove arrives", () => {
        const app = fakePort();
        let calls = 0;
        subscribeAway(() => calls++);
        expect([getAway(), pauseCount()]).toEqual([false, 0]);
        app.reply("pause");
        expect([getAway(), pauseCount()]).toEqual([true, 1]);
        app.reply("resume");
        app.reply("pause");
        expect([getAway(), pauseCount()]).toEqual([true, 2]);
        expect(calls).toBe(3);
    });
});
