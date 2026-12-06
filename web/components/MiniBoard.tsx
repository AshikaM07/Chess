import { isLight, pieceOf, placement, squareAt } from "@/lib/board";
import type { Side } from "@/lib/game";
import PieceView from "./PieceView";
import styles from "./ui.module.css";

/** A small static board for cards (saved games, Continue game): no coordinates, nothing to click. */
export default function MiniBoard({ fen, size, orientation = "white", lastMove = null }: { fen: string; size: number; orientation?: Side; lastMove?: string | null }) {
    const pieces = placement(fen);
    const marks = lastMove ? [lastMove.slice(0, 2), lastMove.slice(2, 4)] : [];
    const cells = [];
    for (let row = 0; row < 8; row++) {
        for (let col = 0; col < 8; col++) {
            const sq = squareAt(row, col, orientation);
            const code = pieces.get(sq);
            cells.push(
                <span key={sq} className={`${isLight(sq) ? styles.miniLight : styles.miniDark} ${marks.includes(sq) ? styles.miniLast : ""}`}>
                    {code && <PieceView piece={pieceOf(code)} />}
                </span>,
            );
        }
    }
    return (
        <div className={styles.mini} style={{ width: size, height: size }} role="img" aria-label="Board position">
            {cells}
        </div>
    );
}
