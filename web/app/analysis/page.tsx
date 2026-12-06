import type { Metadata } from "next";
import Analysis from "@/components/Analysis";

export const metadata: Metadata = { title: "Analyse a game · Ply" };

export default function AnalysisPage() {
    return <Analysis />;
}
