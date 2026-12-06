import type { DepthPoint } from "@/lib/thinking";
import styles from "./ThinkingPanel.module.css";

/**
 * "Search depth over time" (design canvas): the depth reached against
 * elapsed time for the current search, as one SVG polyline and an area
 * under it on a 100 x 40 grid (no chart library). The line runs on at the
 * last depth to `nowMs` while the search goes on.
 */
export function depthPath(graph: readonly DepthPoint[], nowMs: number): { points: string; area: string } {
    if (!graph.length) return { points: "", area: "" };
    const last = graph[graph.length - 1]!;
    const span = Math.max(nowMs, last.timeMs, 1);
    const maxDepth = Math.max(24, ...graph.map((p) => p.depth));
    const x = (t: number) => ((t / span) * 100).toFixed(1);
    const y = (d: number) => (40 - (d / maxDepth) * 36).toFixed(1);
    const xy = graph.map((p) => [x(p.timeMs), y(p.depth)]);
    if (nowMs > last.timeMs) xy.push([x(nowMs), y(last.depth)]);
    const points = xy.map((a) => a.join(",")).join(" ");
    const area = `M${xy[0]![0]} 40 L${xy.map((a) => a.join(" ")).join(" L")} L${xy[xy.length - 1]![0]} 40Z`;
    return { points, area };
}

export default function DepthGraph({ graph, nowMs, compact = false }: { graph: readonly DepthPoint[]; nowMs: number; compact?: boolean }) {
    const { points, area } = depthPath(graph, nowMs);
    return (
        <svg
            className={compact ? styles.spark : undefined}
            width={compact ? 96 : "100%"}
            height={compact ? 32 : 56}
            viewBox="0 0 100 40"
            preserveAspectRatio="none"
            aria-hidden="true"
            data-testid="depth-graph"
        >
            {!compact && <path className={styles.grid} d="M0 10H100M0 20H100M0 30H100" vectorEffect="non-scaling-stroke" />}
            {area && <path className={styles.area} d={area} />}
            {points && <polyline className={styles.trace} points={points} vectorEffect="non-scaling-stroke" />}
        </svg>
    );
}
