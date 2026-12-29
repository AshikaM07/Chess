import { describe, expect, it } from "vitest";
import { analyticsAllowed } from "./SiteAnalytics";

describe("SiteAnalytics", () => {
    it("runs only on the deployed site while online", () => {
        expect(analyticsAllowed("ply-chess.vercel.app", true)).toBe(true);
        expect(analyticsAllowed("ply-chess.vercel.app", false)).toBe(false);
        for (const local of ["localhost", "127.0.0.1", "[::1]"]) expect(analyticsAllowed(local, true)).toBe(false);
    });
});
