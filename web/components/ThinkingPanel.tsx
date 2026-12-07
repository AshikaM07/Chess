import { countText, scoreNote, scoreText, speedText, type SearchView } from "@/lib/thinking";
import DepthGraph from "./DepthGraph";
import styles from "./ThinkingPanel.module.css";

export interface ThinkingPanelProps {
    view: SearchView | null;
    /** The PV in numbered SAN (thinking.numberLine), or null until the engine's san answer arrives. */
    line: string[] | null;
    thinking: boolean;
    /** Elapsed time of the search, for the status line and the depth graph. */
    nowMs: number;
    compact?: boolean;
    /** Overrides the status text ("Ply is thinking" / "Ply's view"). */
    status?: string;
    /** The note when there is no search and none running (default "No search yet"). */
    empty?: string;
}

const seconds = (ms: number) => `${(ms / 1000).toFixed(1)} s`;

/** The thinking panel (design canvas "ThinkingPanel"), full or compact. */
export default function ThinkingPanel({ view, line, thinking, nowMs, compact = false, status, empty = "No search yet" }: ThinkingPanelProps) {
    const tokens = line ?? view?.pv.slice(0, 8) ?? [];
    let moveIndex = 0;
    const right = thinking ? seconds(nowMs) : view?.depth ? `depth ${view.depth}` : "";
    return (
        <section
            className={`${styles.panel} ${compact ? styles.compact : ""} ${thinking ? styles.thinking : ""}`}
            aria-label="Ply's thinking"
            data-testid="thinking-panel"
        >
            <div className={styles.status}>
                <span className={styles.dot} aria-hidden="true" />
                <span className={styles.statusText}>{status ?? (thinking ? "Ply is thinking" : "Ply’s view")}</span>
                {thinking && (
                    <span className={styles.dots} aria-hidden="true">
                        <span />
                        <span />
                        <span />
                    </span>
                )}
                <span className={styles.right}>{right}</span>
            </div>

            <div className={styles.scoreRow}>
                <span className={styles.score} data-testid="score">
                    {view?.score ? scoreText(view.score) : "…"}
                </span>
                <span className={styles.note}>{view?.score ? scoreNote(view.score) : thinking ? "Searching…" : empty}</span>
            </div>

            <div className={styles.lineBox}>
                {!compact && <span className={styles.label}>Best line</span>}
                <div className={styles.line} data-testid="best-line">
                    {tokens.map((t, i) => {
                        const isNumber = /^\d+(\.|…)$/.test(t);
                        const cls = isNumber ? styles.num : moveIndex++ < 2 ? styles.lead : undefined;
                        return (
                            <span key={i} className={cls}>
                                {t}
                            </span>
                        );
                    })}
                </div>
            </div>

            <div className={styles.statsRow}>
                <dl className={styles.stats}>
                    <div>
                        <dd>{view?.depth || "—"}</dd>
                        <dt>Depth</dt>
                    </div>
                    <div>
                        <dd>{view ? speedText(view.nps) : "—"}</dd>
                        <dt>Speed</dt>
                    </div>
                    <div>
                        <dd>{view?.nodes ? countText(view.nodes) : "—"}</dd>
                        <dt>Nodes</dt>
                    </div>
                </dl>
                {compact && <DepthGraph graph={view?.graph ?? []} nowMs={nowMs} compact />}
            </div>

            {!compact && (
                <div className={styles.lineBox}>
                    <div className={styles.graphHead}>
                        <span className={styles.label}>Search depth over time</span>
                        <span className={styles.graphTime}>
                            0 – {seconds(nowMs)}
                            {thinking ? " · searching" : ""}
                        </span>
                    </div>
                    <div className={styles.graph}>
                        <DepthGraph graph={view?.graph ?? []} nowMs={nowMs} />
                    </div>
                </div>
            )}
        </section>
    );
}
