import type { Metadata } from "next";
import Play from "@/components/Play";

export const metadata: Metadata = { title: "Play · Ply" };

export default function PlayPage() {
    return <Play />;
}
