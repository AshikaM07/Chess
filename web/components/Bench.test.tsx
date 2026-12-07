// @vitest-environment jsdom
// The hidden /bench/ page: five runs, each one's numbers, the median.
import { cleanup, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, describe, expect, it } from "vitest";
import { PlyEngine, type WorkerLike } from "@/lib/ply-engine";
import Bench, { medianNps, parseBench } from "./Bench";

afterEach(cleanup);

const summary = (ms: number, nodes = 289924) => [
    "===========================",
    "Depth           : 5",
    "Positions       : 8",
    `Total time (ms) : ${ms}`,
    `Nodes searched  : ${nodes}`,
    `Nodes/second    : ${Math.round((nodes * 1000) / ms)}`,
    "Quiescence nodes: 100000 (34.5%)",
];

/** An engine that answers uci, isready and bench (with the given times, one per run). */
function fakeEngine(times: number[], nodes = 289924) {
    const listeners: ((e: { data: unknown }) => void)[] = [];
    const emit = (lines: string[]) => setTimeout(() => lines.forEach((data) => listeners.forEach((fn) => fn({ data }))), 1);
    const worker: WorkerLike = {
        postMessage: (m) => {
            if (m === "uci") emit(["id name Ply", "uciok"]);
            else if (m === "isready") emit(["readyok"]);
            else if (m === "bench") emit(summary(times.shift() ?? 1000, nodes));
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
        expect(parseBench(summary(6726))).toEqual({ nodes: 289924, ms: 6726, nps: 43105 });
        expect(parseBench(["Nodes searched  : 5"])).toBeNull();
    });

    it("medianNps is the middle of five", () => {
        const runs = [5, 1, 4, 2, 3].map((nps) => ({ nodes: 1, ms: 1, nps }));
        expect(medianNps(runs)).toBe(3);
    });

    it("Run bench 5 times: a row per run, then the median and the node check", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1100, 900, 1200, 1050])} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toBe("Median 276118 nodes/s · nodes 289924 every run"), { timeout: 3000 });
        expect(screen.getAllByTestId("bench-run")).toHaveLength(5);
        expect(screen.getByTestId("bench-build").textContent).toContain("Web (WebAssembly engine)");
    });

    it("a wrong node count is called out", async () => {
        render(<Bench createEngine={fakeEngine([1000, 1000, 1000, 1000, 1000], 289925)} />);
        const run = screen.getByRole("button", { name: "Run bench 5 times" });
        await waitFor(() => expect((run as HTMLButtonElement).disabled).toBe(false));
        await userEvent.click(run);
        await waitFor(() => expect(screen.getByTestId("bench-result").textContent).toContain("NODE COUNT WRONG"), { timeout: 3000 });
    });
});
