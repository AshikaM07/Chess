import type { Metadata } from "next";
import Saved from "@/components/Saved";

export const metadata: Metadata = { title: "Saved games · Ply" };

export default function SavedPage() {
    return <Saved />;
}
