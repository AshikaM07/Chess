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
        expect(s).toEqual({ rtMs: 40, engineMs: 31.1, positionMs: 30, legalMs: 1, inMs: 0.6, busyMs: 0, busyWith: "", backMs: 8, stopped: true });
    });

    it("an earlier command still running when the page sent is counted as the wait", () => {
        const lines = [
            "plytiming san 995.000 995.100 1020.000", // still running at 1000: the message waits until 1020
            "plytiming position 1020.100 1020.200 1020.300",
            "plytiming legalmoves 1020.400 1020.500 1021.000",
        ];
        const s = legalSample(1000, 1022, lines, false);
        expect(s.inMs).toBe(20.2);
        expect(s.busyMs).toBe(20);
        expect(s.busyWith).toBe("san");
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
