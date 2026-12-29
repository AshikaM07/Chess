"use client";

// Vercel Web Analytics: page-view counts on the deployed website, the
// owner's choice (2026-12-29). Vercel serves its script only on its own
// deployments, so this does nothing on a local server (the e2e tests'
// 127.0.0.1, `next dev`) or while offline: the request would fail there.
// The Android app's build leaves it out (app/layout.tsx).
//
// inject() is what @vercel/analytics/next's <Analytics/> calls; imported
// after the page loads, it adds nothing to first-load JS (budgets.json).
// Without the component, Vercel's script counts client-side page changes
// itself (its auto-tracking stays on).
import { useEffect } from "react";

const LOCAL_HOSTS = new Set(["localhost", "127.0.0.1", "[::1]"]);

export function analyticsAllowed(hostname: string, online: boolean): boolean {
    return online && !LOCAL_HOSTS.has(hostname);
}

export default function SiteAnalytics() {
    useEffect(() => {
        if (!analyticsAllowed(window.location.hostname, navigator.onLine)) return;
        void import("@vercel/analytics").then((m) => m.inject({ framework: "next" }));
    }, []);
    return null;
}
