import type { Metadata } from "next";
import Settings from "@/components/Settings";

export const metadata: Metadata = { title: "Settings · Ply" };

export default function SettingsPage() {
    return <Settings />;
}
