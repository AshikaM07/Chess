import type { Metadata, Viewport } from "next";
import { Inter, JetBrains_Mono } from "next/font/google";
import type { ReactNode } from "react";
import { PREFS_BOOT_SCRIPT } from "@/lib/prefs";
import PrefsApplier from "@/components/PrefsApplier";
import { PwaBoot } from "@/components/Pwa";
import SiteAnalytics from "@/components/SiteAnalytics";
import "./globals.css";

// Self-hosted at build time (no request to Google from the app), so they
// work offline. Both SIL Open Font License 1.1 (credited in About).
const inter = Inter({ subsets: ["latin"], variable: "--font-inter", display: "swap" });
const mono = JetBrains_Mono({ subsets: ["latin"], weight: ["400", "500", "600"], variable: "--font-jetbrains-mono", display: "swap" });

export const metadata: Metadata = {
    title: "Ply",
    description: "Play chess against Ply, an engine that runs on your device.",
    // iOS: Add to Home Screen uses these (it ignores the manifest's icons);
    // its icon is app/apple-icon.png (Next's file convention, which keeps the
    // icon.svg link: setting `icons` here would replace it).
    appleWebApp: { capable: true, title: "Ply", statusBarStyle: "black-translucent" },
};

export const viewport: Viewport = {
    width: "device-width",
    initialScale: 1,
    themeColor: [
        { media: "(prefers-color-scheme: light)", color: "#f4f3ee" },
        { media: "(prefers-color-scheme: dark)", color: "#0d1110" },
    ],
};

export default function RootLayout({ children }: { children: ReactNode }) {
    return (
        <html lang="en" className={`${inter.variable} ${mono.variable}`} suppressHydrationWarning>
            <head>
                {/* Settings' theme and board choices, before the first paint. */}
                <script dangerouslySetInnerHTML={{ __html: PREFS_BOOT_SCRIPT }} />
            </head>
            <body>
                <PrefsApplier />
                <PwaBoot />
                {children}
                {/* Page-view counts, website only (components/SiteAnalytics.tsx). */}
                {process.env.NEXT_PUBLIC_PLY_TARGET !== "android" && <SiteAnalytics />}
            </body>
        </html>
    );
}
