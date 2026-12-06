// @vitest-environment jsdom
import { cleanup, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import { emptySearch } from "@/lib/thinking";
import { depthPath } from "./DepthGraph";
import EvalBar from "./EvalBar";
import ThinkingPanel from "./ThinkingPanel";

afterEach(cleanup);

describe("EvalBar", () => {
    it("fills White's share from the score, with the score as its value text", () => {
        const { container } = render(<EvalBar score={{ kind: "cp", value: 62 }} orientation="vertical" />);
        const meter = screen.getByRole("meter");
        expect(meter.getAttribute("aria-valuetext")).toBe("+0.62");
        expect(meter.getAttribute("aria-valuenow")).toBe("58");
        expect((container.querySelector(".fill") as HTMLElement).style.height).toBe("58.4%");
        expect(meter.textContent).toBe("0.6");
    });
    it("caps a mate: full bar, label M", () => {
        const { container } = render(<EvalBar score={{ kind: "mate", value: -3 }} orientation="vertical" />);
        expect((container.querySelector(".fill") as HTMLElement).style.height).toBe("0%");
        expect(screen.getByRole("meter").textContent).toBe("M");
        expect(screen.getByRole("meter").getAttribute("aria-valuetext")).toBe("#-3");
    });
    it("horizontal: width instead of height; breathes while thinking", () => {
        const { container } = render(<EvalBar score={{ kind: "cp", value: -5000 }} orientation="horizontal" thinking />);
        expect((container.querySelector(".fill") as HTMLElement).style.width).toBe("3%");
        expect(screen.getByRole("meter").classList).toContain("thinking");
    });
});

describe("depth graph", () => {
    it("plots depth against time on a 100 x 40 grid, running on to now", () => {
        const g = [
            { timeMs: 0, depth: 1 },
            { timeMs: 500, depth: 12 },
            { timeMs: 1000, depth: 24 },
        ];
        expect(depthPath(g, 1000).points).toBe("0.0,38.5 50.0,22.0 100.0,4.0");
        expect(depthPath(g, 2000).points).toBe("0.0,38.5 25.0,22.0 50.0,4.0 100.0,4.0");
        expect(depthPath(g, 1000).area).toBe("M0.0 40 L0.0 38.5 L50.0 22.0 L100.0 4.0 L100.0 40Z");
        expect(depthPath([], 100)).toEqual({ points: "", area: "" });
    });
});

describe("ThinkingPanel", () => {
    it("shows depth, speed, nodes, the numbered line and the graph", () => {
        const view = { ...emptySearch("white"), depth: 17, nps: 1_380_000, nodes: 6_100_000, score: { kind: "cp" as const, value: 48 }, pv: ["g1f3"], graph: [{ timeMs: 0, depth: 1 }] };
        render(<ThinkingPanel view={view} line={["13.", "Nd5", "Bxd5"]} thinking nowMs={1100} />);
        const panel = screen.getByTestId("thinking-panel");
        expect(panel.textContent).toContain("Ply is thinking");
        expect(panel.textContent).toContain("1.1 s");
        expect(screen.getByTestId("score").textContent).toBe("+0.48");
        expect(panel.textContent).toContain("White is slightly better");
        expect(panel.textContent).toContain("1.38 Mn/s");
        expect(panel.textContent).toContain("6.1M");
        expect(screen.getByTestId("best-line").textContent).toBe("13.Nd5Bxd5");
        expect(panel.textContent).toContain("Search depth over time");
        expect(screen.getByTestId("depth-graph").querySelector("polyline")).not.toBeNull();
    });
    it("before any search: placeholders, no graph line", () => {
        render(<ThinkingPanel view={null} line={null} thinking={false} nowMs={0} compact />);
        expect(screen.getByTestId("score").textContent).toBe("…");
        expect(screen.getByTestId("thinking-panel").textContent).toContain("No search yet");
        expect(screen.getByTestId("depth-graph").querySelector("polyline")).toBeNull();
    });
});
