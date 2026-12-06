import { describe, expect, it } from "vitest";
import { DEFAULT_SETTINGS, goParams, settingsText } from "./strength";

describe("strength", () => {
    it("maps levels to a depth cap plus the time per move", () => {
        expect(goParams({ strength: "easy", moveTimeMs: 500, clock: null })).toBe("depth 2 movetime 500");
        expect(goParams({ strength: "medium", moveTimeMs: 1500, clock: null })).toBe("depth 5 movetime 1500");
        expect(goParams({ strength: "hard", moveTimeMs: 5000, clock: null })).toBe("depth 9 movetime 5000");
        expect(goParams({ strength: "max", moveTimeMs: 1500, clock: null })).toBe("movetime 1500");
    });
    it("defaults to Medium at 1.5 s, as in the design", () => {
        expect(DEFAULT_SETTINGS).toEqual({ strength: "medium", moveTimeMs: 1500, clock: null });
        expect(settingsText({ strength: "hard", moveTimeMs: 1500, clock: "5+3" })).toBe("Hard · 5 + 3 clock");
        expect(settingsText(DEFAULT_SETTINGS)).toBe("Medium · 1.5 s per move");
    });
});
