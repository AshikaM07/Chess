import type { Metadata } from "next";
import Bench from "@/components/Bench";

// A hidden page (no link to it anywhere): bench on this device, for
// comparing the web's WASM engine with the Android app's native one
// (DESIGN.md, "The Android app").
export const metadata: Metadata = { title: "Bench · Ply", robots: { index: false, follow: false } };

export default function BenchPage() {
    return <Bench />;
}
