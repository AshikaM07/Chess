// @vitest-environment jsdom
import { afterEach, describe, expect, it, vi } from "vitest";
import { engineBlock, hasWasmSimd } from "./support";
import { resetNativeForTests, type NativePort } from "./native";

const setIsolated = (v: boolean) => Object.defineProperty(window, "crossOriginIsolated", { value: v, configurable: true });

afterEach(() => {
    vi.restoreAllMocks();
    delete (window as unknown as { PlyNative?: NativePort }).PlyNative;
    resetNativeForTests();
});

describe("engine support", () => {
    it("the SIMD probe is a real SIMD module: valid where SIMD exists (Node has it)", () => {
        expect(hasWasmSimd()).toBe(true);
    });

    it("isolated with SIMD: the engine can start", () => {
        setIsolated(true);
        expect(engineBlock()).toBeNull();
    });

    it("not isolated comes first; then no SIMD is too old", () => {
        setIsolated(false);
        expect(engineBlock()).toBe("not-isolated");
        setIsolated(true);
        vi.spyOn(WebAssembly, "validate").mockReturnValue(false);
        expect(engineBlock()).toBe("too-old");
    });

    it("the Android app (native engine) needs neither", () => {
        vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "android");
        try {
            setIsolated(false);
            vi.spyOn(WebAssembly, "validate").mockReturnValue(false);
            expect(engineBlock()).toBeNull();
        } finally {
            vi.unstubAllEnvs();
            setIsolated(true);
        }
    });

    it("a browser that throws on validate counts as too old", () => {
        setIsolated(true);
        vi.spyOn(WebAssembly, "validate").mockImplementation(() => {
            throw new Error("no");
        });
        expect(hasWasmSimd()).toBe(false);
        expect(engineBlock()).toBe("too-old");
    });
});
