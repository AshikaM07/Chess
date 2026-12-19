// @vitest-environment jsdom
// The hidden /bench/ page: five runs, each one's numbers, the median.
import { cleanup, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, describe, expect, it } from "vitest";
import { PlyEngine, type WorkerLike } from "@/lib/ply-engine";
import Bench, { evalChoices, medianNps, parseBench } from "./Bench";

afterEach(cleanup);

const summary = (ms: number, nodes = 289924, evalLine: string | null = "classic") => [
    "===========================",
    ...(evalLine === null ? [] : [`Eval            : ${evalLine}`]),
    "Depth           : 5",
    "Positions       : 8",
    `Total time (ms) : ${ms}`,
    `Nodes searched  : ${nodes}`,
    `Nodes/second    : ${Math.round((nodes * 1000) / ms)}`,
    "Quiescence nodes: 100000 (34.5%)",
];

/** An engine that answers uci, isready and bench (with the given times, one per run). */
function fakeEngine(times: number[], nodes = 289924, evalLine: string | null = "classic") {
    const listeners: ((e: { data: unknown }) => void)[] = [];
    const emit = (lines: string[]) => setTimeout(() => lines.forEach((data) => listeners.forEach((fn) => fn({ data }))), 1);
    const worker: WorkerLike = {
        postMessage: (m) => {
            if (m === "uci") emit(["id name Ply", "uciok"]);
            else if (m === "isready") emit(["readyok"]);
            else if (m === "bench") emit(summary(times.shift() ?? 1000, nodes, evalLine));
        },
        addEventListener: (type: string, fn: never) => {
            if (type === "message") listeners.push(fn);
        },
        terminate: () => {},
    };
    return () => new PlyEngine(worker);
}

describe("bench", () => {
    it("parseBench reads nodes and ms, and works out nodes per second", () => {
        expect(parseBench(summary(6726))).toEqual({ nodes: 289924, ms: 6726, nps: 43105, evalName: "classic" });
        expect(parseBench(summary(6726, 246993, "nnue ply-75ffcda4.nnue"))?.evalName).toBe("nnue");
        // An engine from before the Eval option prints no Eval line: classic.
        expect(parseBench(summary(6726, 289924, null))?.evalName).toBe("classic");
        expect(parseBench(["Nodes searched  : 5"])).toBeNull();
    });

    it("medianNps is the middle of five", () => {
        const runs = [5, 1, 4, 2, 3].map((nps) => ({ nodes: 1, ms: 1, nps, evalName: "classic" as const }));
        expect(medianNps(runs)).toBe(3);
    });

    it("Run bench 5 times: a row per run, then the median and the node check", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1100, 900, 1200, 1050])} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toBe("Median 276118 nodes/s · nodes 289924 every run (classic)"), { timeout: 3000 });
        expect(screen.getAllByTestId("bench-run")).toHaveLength(5);
        expect(screen.getByTestId("bench-build").textContent).toContain("Web (WebAssembly engine)");
    });

    it("the app's engine (nnue by default) is checked against the nnue number", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1000, 1000, 1000, 1000], 246993, "nnue ply-75ffcda4.nnue")} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("nodes 246993 every run (nnue)"), { timeout: 3000 });
    });

    it("the classic number from an nnue engine is wrong", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1000, 1000, 1000, 1000], 289924, "nnue ply-75ffcda4.nnue")} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("NODE COUNT WRONG"), { timeout: 3000 });
    });

    it("a wrong node count is called out", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1000, 1000, 1000, 1000], 289925)} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("NODE COUNT WRONG"), { timeout: 3000 });
    });

    it("evalChoices reads the engine's Eval option and its default", () => {
        const line = "option name Eval type combo default nnue var classic var nnue";
        expect(evalChoices(["option name Hash type spin default 32 min 1 max 256", line])).toEqual({ evals: ["classic", "nnue"], initial: "nnue" });
        expect(evalChoices(["option name Hash type spin default 32 min 1 max 256"])).toBeNull();
    });

    // The app's engine has both evals: /bench/ offers the choice and sets it before the runs.
    it("with an Eval option: the website starts on its own eval (classic), and NNUE can be chosen", async () => {
        const sent: string[] = [];
        let evalNow = "nnue";
        const listeners: ((e: { data: unknown }) => void)[] = [];
        const emit = (lines: string[]) => setTimeout(() => lines.forEach((data) => listeners.forEach((fn) => fn({ data }))), 1);
        const worker: WorkerLike = {
            postMessage: (m) => {
                sent.push(m);
                if (m === "uci") emit(["id name Ply", "option name Eval type combo default nnue var classic var nnue", "uciok"]);
                else if (m.startsWith("setoption name Eval value ")) evalNow = m.split(" ").at(-1)!;
                else if (m === "isready") emit(["readyok"]);
                else if (m === "bench") emit(summary(1000, evalNow === "nnue" ? 246993 : 289924, evalNow === "nnue" ? "nnue ply-75ffcda4.nnue" : "classic"));
            },
            addEventListener: (type: string, fn: never) => {
                if (type === "message") listeners.push(fn);
            },
            terminate: () => {},
        };
        render(<Bench createEngine={() => new PlyEngine(worker)} />);
        const classic = await screen.findByRole("button", { name: "Classic" });
        expect(classic.getAttribute("aria-pressed")).toBe("true");  // WEB_EVAL, not the engine's default
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("nodes 289924 every run (classic)"), { timeout: 3000 });
        expect(sent.indexOf("setoption name Eval value classic")).toBeLessThan(sent.indexOf("bench"));
        await userEvent.click(screen.getByRole("button", { name: "NNUE" }));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("nodes 246993 every run (nnue)"), { timeout: 3000 });
    });

    it("no Eval option (the website's ply.wasm today): no choice shown", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1000, 1000, 1000, 1000])} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        expect(screen.queryByRole("group", { name: "Eval" })).toBeNull();
    });
});
