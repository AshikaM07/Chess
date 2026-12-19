import { readFileSync } from "node:fs";
import { describe, expect, it } from "vitest";
import { NET_NAME } from "./net";

describe("NET_NAME", () => {
    it("is the net the engine embeds (engine/CMakeLists.txt, PLY_NET)", () => {
        const cmake = readFileSync(new URL("../../engine/CMakeLists.txt", import.meta.url), "utf-8");
        const embedded = /set\(PLY_NET "\$\{CMAKE_CURRENT_SOURCE_DIR\}\/nets\/([^"]+)"/.exec(cmake)?.[1];
        expect(embedded).toBe(NET_NAME);
    });
});
