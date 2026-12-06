import { describe, expect, it } from "vitest";
import { clockGoParams, clockText, flagged, newClock, press, remaining, startClock, stopClock } from "./clock";

const tc = { baseMs: 180_000, incMs: 2_000 };

describe("clock", () => {
    it("runs the side to move, charges it on press, adds the increment, starts the other", () => {
        let c = startClock(newClock(tc), "white", 1000);
        expect(remaining(c, "white", 6000)).toBe(175_000);
        expect(remaining(c, "black", 6000)).toBe(180_000);
        c = press(c, 6000);  // White moved after 5 s
        expect(c.running).toBe("black");
        expect(remaining(c, "white", 9000)).toBe(177_000);  // 175 s + 2 s increment, not running
        expect(remaining(c, "black", 9000)).toBe(177_000);
        c = press(c, 9000);
        expect(remaining(c, "black", 9000)).toBe(179_000);
    });

    it("flags the running side at zero, and stops", () => {
        let c = startClock(newClock({ baseMs: 1000, incMs: 0 }), "black", 0);
        expect(flagged(c, 999)).toBeNull();
        expect(flagged(c, 1000)).toBe("black");
        c = stopClock(c, 1500);
        expect(c.running).toBeNull();
        expect(c.black).toBe(0);
        expect(flagged(c, 5000)).toBeNull();
    });

    it("formats time: m:ss, tenths under ten seconds", () => {
        expect(clockText(180_000)).toBe("3:00");
        expect(clockText(299_001)).toBe("5:00");
        expect(clockText(61_000)).toBe("1:01");
        expect(clockText(9_440)).toBe("0:09.4");
        expect(clockText(-5)).toBe("0:00.0");
    });

    it("go: the engine's own clock handling at full strength, a budget with a depth cap", () => {
        const c = startClock(newClock(tc), "black", 0);
        expect(clockGoParams(c, "black", 30_000, null)).toBe("wtime 180000 btime 150000 winc 2000 binc 2000");
        // 150 s left: 150000/30 + 1500 = 6500 ms.
        expect(clockGoParams(c, "black", 30_000, 9)).toBe("depth 9 movetime 6500");
        // 1 s left: the 100 ms floor. 150 ms left: at most half of it.
        expect(clockGoParams(startClock(newClock({ baseMs: 1000, incMs: 0 }), "white", 0), "white", 0, 5)).toBe("depth 5 movetime 100");
        expect(clockGoParams(startClock(newClock({ baseMs: 150, incMs: 0 }), "white", 0), "white", 0, 5)).toBe("depth 5 movetime 75");
    });
});
