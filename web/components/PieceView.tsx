import type { Piece } from "@/lib/board";
import styles from "./Board.module.css";

// Placeholder pieces (a letter in a disc) until a licensed piece set is
// chosen (DESIGN.md). Every piece is drawn here, so a set swaps in one place.
export default function PieceView({ piece }: { piece: Piece }) {
    return (
        <span className={`${styles.piece} ${piece.color === "white" ? styles.white : styles.black}`} aria-hidden="true">
            {piece.type === "P" ? "" : piece.type}
        </span>
    );
}
