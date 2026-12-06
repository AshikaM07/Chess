import type { ReactNode } from "react";
import { pieceOf, type PieceCode } from "@/lib/board";
import Icon from "./Icon";
import Logo from "./Logo";
import PieceView from "./PieceView";
import styles from "./PlayerBar.module.css";

const ORDER = "qrbnp";

/** A player row above or below the board (design canvas "PlayerBar"). */
export default function PlayerBar({
    who,
    sub,
    captured,
    diff,
    thinking = false,
    active = null,
    clock = null,
}: {
    who: "ply" | "you";
    sub: string;
    /** Pieces this player has captured, as FEN letters. */
    captured: string;
    /** Material lead, e.g. "+2", or "". */
    diff: string;
    thinking?: boolean;
    /** A label for the active pill ("Your move"), or null. */
    active?: string | null;
    /** A clock game's clock (ClockText), or null. */
    clock?: ReactNode;
}) {
    const caps = [...captured].sort((a, b) => ORDER.indexOf(a.toLowerCase()) - ORDER.indexOf(b.toLowerCase()));
    return (
        <div className={styles.bar} data-testid={`player-${who}`}>
            {who === "ply" ? (
                <Logo size={36} />
            ) : (
                <div className={styles.avatar}>
                    <Icon name="user" size={20} />
                </div>
            )}
            <div className={styles.who}>
                <div className={styles.nameRow}>
                    <span className={styles.name}>{who === "ply" ? "Ply" : "You"}</span>
                    <span className={styles.sub}>{sub}</span>
                </div>
                <div className={styles.caps} aria-label={caps.length ? `Captured: ${caps.length} pieces` : undefined}>
                    {caps.map((c, i) => (
                        <span key={i} className={styles.cap}>
                            <PieceView piece={pieceOf(c as PieceCode)} />
                        </span>
                    ))}
                    {diff && <span className={styles.diff}>{diff}</span>}
                </div>
            </div>
            {thinking && (
                <span className={`${styles.pill} ${styles.thinking}`}>
                    Thinking
                    <span className={styles.pillDots} aria-hidden="true">
                        <span />
                        <span />
                        <span />
                    </span>
                </span>
            )}
            {active && <span className={`${styles.pill} ${styles.active}`}>{active}</span>}
            {clock}
        </div>
    );
}
