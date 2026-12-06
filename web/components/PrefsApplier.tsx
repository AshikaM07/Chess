"use client";

import { useEffect } from "react";
import { applyPrefs, loadPrefs } from "@/lib/prefs";

/** Applies Settings' choices from IndexedDB (the source of truth) once the page runs. */
export default function PrefsApplier() {
    useEffect(() => {
        loadPrefs()
            .then(applyPrefs)
            .catch(() => {});
    }, []);
    return null;
}
