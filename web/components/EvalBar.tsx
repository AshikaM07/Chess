import type { Score } from "@/lib/ply-engine";
import { scoreText, whiteShare } from "@/lib/thinking";
import styles from "./EvalBar.module.css";

/**
 * The evaluation bar (design canvas "EvalBar"): White's share from a
 * capped logistic curve of the score (lib/thinking whiteShare); a mate
 * fills it. Changes animate (0.6 s), and the bar breathes while Ply thinks;
 * both are off under prefers-reduced-motion.
 */
export default function EvalBar({
    score,
    orientation,
    thinking = false,
}: {
    score: Score | null;
    orientation: "horizontal" | "vertical";
    thinking?: boolean;
}) {
    const share = whiteShare(score);
    const pct = `${(share * 100).toFixed(1)}%`;
    const vertical = orientation === "vertical";
    const label = score?.kind === "mate" ? "M" : score ? (Math.abs(score.value) / 100).toFixed(1) : "";
    return (
        <div
            className={`${styles.bar} ${vertical ? styles.vertical : styles.horizontal} ${thinking ? styles.thinking : ""}`}
            role="meter"
            aria-label="Evaluation, White's point of view"
            aria-valuemin={0}
            aria-valuemax={100}
            aria-valuenow={Math.round(share * 100)}
            aria-valuetext={score ? scoreText(score) : "no evaluation yet"}
            data-share={share.toFixed(3)}
        >
            <div className={styles.fill} style={vertical ? { height: pct } : { width: pct }} />
            <div className={styles.marker} style={vertical ? { bottom: pct } : { left: pct }} />
            {vertical && label && <span className={`${styles.label} ${share >= 0.5 ? styles.labelWhite : styles.labelBlack}`}>{label}</span>}
        </div>
    );
}
