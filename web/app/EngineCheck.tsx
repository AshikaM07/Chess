"use client";

import { useEffect, useState, useSyncExternalStore } from "react";
import { createPlyEngine } from "@/lib/ply-engine";

const noSubscribe = () => () => {};

export default function EngineCheck() {
    // null while pre-rendered (static export), then the browser's value.
    const isolated = useSyncExternalStore(noSubscribe, () => self.crossOriginIsolated, () => null);
    const [engine, setEngine] = useState("loading…");

    useEffect(() => {
        if (!isolated) return;
        const ply = createPlyEngine();
        const t0 = performance.now();
        ply.init()
            .then((id) => setEngine(`${id.name}, loaded in ${Math.round(performance.now() - t0)} ms`))
            .catch((e: Error) => setEngine(`failed: ${e.message}`));
        return () => ply.quit();
    }, [isolated]);

    return (
        <p data-testid="engine-check">
            crossOriginIsolated: <b>{String(isolated)}</b>
            <br />
            engine: <b>{isolated === false ? "not started: the page isn't cross-origin isolated" : engine}</b>
        </p>
    );
}
