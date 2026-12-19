import { isAndroid } from "./native";

/**
 * Can this browser run Ply's engine? The website's engine is ply.wasm in a
 * worker with shared memory (needs cross-origin isolation) and, from the NNUE
 * build on, WebAssembly SIMD (Chrome 91+, Firefox 89+, Safari 16.4+). The
 * Android app runs the native engine and needs neither.
 */
export type EngineBlock = "not-isolated" | "too-old";

/**
 * A tiny module using one SIMD instruction (i32.const 0, i8x16.splat,
 * i8x16.popcnt): valid only where the browser has WebAssembly SIMD.
 */
const SIMD_PROBE = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 5, 1, 96, 0, 1, 123, 3, 2, 1, 0, 10, 10, 1, 8, 0, 65, 0, 253, 15, 253, 98, 11]);

export function hasWasmSimd(): boolean {
    try {
        return typeof WebAssembly === "object" && WebAssembly.validate(SIMD_PROBE);
    } catch {
        return false;
    }
}

/** Why the engine can't start here, or null if it can. */
export function engineBlock(): EngineBlock | null {
    if (isAndroid()) return null;
    if (!self.crossOriginIsolated) return "not-isolated";
    if (!hasWasmSimd()) return "too-old";
    return null;
}

/** The status line for a block. */
export const BLOCK_STATUS: Record<EngineBlock, string> = {
    "not-isolated": "This page isn't cross-origin isolated, so the engine can't start.",
    "too-old": "This browser is too old for Ply's engine.",
};

/** The engine screen's detail for a block. */
export const BLOCK_DETAIL: Record<EngineBlock, string> = {
    "not-isolated": "This page isn't cross-origin isolated (SharedArrayBuffer is unavailable).",
    "too-old": "WebAssembly SIMD is unavailable (needs Chrome 91+, Firefox 89+ or Safari 16.4+).",
};
