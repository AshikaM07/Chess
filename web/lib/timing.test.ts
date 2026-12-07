import { describe, expect, it } from "vitest";
import { legalSample, seeded, stats } from "./timing";

describe("legal-moves timing", () => {
    it("splits a round trip into in, engine and back from the worker's stamps", () => {
        const lines = [
            "plytiming san 990.000 990.100 990.200", // an earlier command: not this round trip
            "plytiming stop 1000.500 1000.600 1000.700",
            "plytiming position 1000.800 1000.900 1030.900", // waited 30 ms for the stopped search
            "plytiming legalmoves 1001.000 1031.000 1032.000",
        ];
        const s = legalSample(1000, 1040, lines, true);
        expect(s).toEqual({ rtMs: 40, engineMs: 31.1, positionMs: 30, legalMs: 1, inMs: 0.6, backMs: 8, stopped: true });
    });

    it("median, 95th percentile and maximum", () => {
        const xs = Array.from({ length: 200 }, (_, i) => i + 1);
        expect(stats(xs)).toEqual({ n: 200, median: 100, p95: 190, max: 200 });
        expect(stats([]).n).toBe(0);
    });

    it("the seeded generator repeats", () => {
        const a = seeded(7);
        const b = seeded(7);
        const xs = Array.from({ length: 5 }, () => a());
        expect(xs).toEqual(Array.from({ length: 5 }, () => b()));
        expect(xs.every((x) => x >= 0 && x < 1)).toBe(true);
    });
});
