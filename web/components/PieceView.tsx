import type { Piece } from "@/lib/board";
import styles from "./Board.module.css";

// "Ply Flat": the original piece set from the Ply design canvas ("Original,
// made for Ply"). Each piece is a few paths on a 40x40 grid: body shapes
// in the piece colour with a dark edge, plus detail lines.
type Part = { d: string; kind: "body" | "line" | "dot" };

const BASE = "M9.5 31.5h21a1.5 1.5 0 0 1 1.5 1.5v1.5a1.5 1.5 0 0 1-1.5 1.5h-21A1.5 1.5 0 0 1 8 34.5V33a1.5 1.5 0 0 1 1.5-1.5Z";
const ball = (x: number, y: number) => `M${x} ${y - 2}a2 2 0 1 1 0 4 2 2 0 0 1 0-4Z`;
const body = (d: string): Part => ({ d, kind: "body" });
const line = (d: string): Part => ({ d, kind: "line" });

const PARTS: Record<Piece["type"], Part[]> = {
    P: [body("M15 31.5c0-5.5 2-9.5 3.5-12h3c1.5 2.5 3.5 6.5 3.5 12Z"), body("M20 8a5 5 0 1 1 0 10 5 5 0 0 1 0-10Z"), body(BASE), line("M16.8 26.5h6.4")],
    R: [
        body("M12 7h3.2v3h3.2V7h3.2v3h3.2V7H28v7.5l-2.5 2.5v11.5l2 3H12.5l2-3V17L12 14.5Z"),
        body(BASE),
        line("M14.6 17.2h10.8"),
        line("M14.6 27.6h10.8"),
    ],
    B: [
        body("M20 6.5c4.6 3.8 6.8 8.6 5.6 13-.5 1.9-1.7 3.4-2.9 4.3L24 31.5h-8l1.3-7.7c-1.2-.9-2.4-2.4-2.9-4.3-1.2-4.4 1-9.2 5.6-13Z"),
        body(ball(20, 4.6)),
        body(BASE),
        line("M22.4 11.4l-4.2 5.2"),
        line("M17.2 24.2h5.6"),
    ],
    N: [
        body("M13 31.5l1.6-8.5c-2.8-.8-4.8-2.6-4.4-4.8l6.8-6.9.9-4.3 3.2 3c6.3.8 9.6 6.6 8.6 14.5l-.8 7Z"),
        body(BASE),
        line("M23.6 13.4c2.3 2.5 2.9 6 2.4 9.6"),
        { d: ball(18.8, 14.2), kind: "dot" },
    ],
    Q: [
        body("M11.5 31.5 9 14l6 6.5 2.2-10L20 19l2.8-8.5L25 20.5l6-6.5-2.5 17.5Z"),
        body(ball(9, 12)),
        body(ball(17.2, 8.6)),
        body(ball(22.8, 8.6)),
        body(ball(31, 12)),
        body(BASE),
        line("M13 27h14"),
    ],
    K: [
        body("M12.5 31.5c-1.5-6.5.5-11.5 7.5-13.5 7 2 9 7 7.5 13.5Z"),
        body("M18.6 4h2.8v3.2h3.2V10h-3.2v6.6h-2.8V10h-3.2V7.2h3.2Z"),
        body(BASE),
        line("M14 26.4h12"),
    ],
};

const COLOURS = {
    white: { main: "#F3EFE4", edge: "#1B201D", detail: "rgba(27,32,29,.55)", dot: "#1B201D" },
    black: { main: "#2A302D", edge: "#0B0F0D", detail: "#AEB8B2", dot: "#AEB8B2" },
};

export default function PieceView({ piece }: { piece: Piece }) {
    const c = COLOURS[piece.color];
    return (
        <svg className={styles.piece} viewBox="0 0 40 40" aria-hidden="true" data-piece={`${piece.color[0]}${piece.type}`}>
            {PARTS[piece.type].map((p, i) => (
                <path
                    key={i}
                    d={p.d}
                    fill={p.kind === "body" ? c.main : p.kind === "dot" ? c.dot : "none"}
                    stroke={p.kind === "body" ? c.edge : p.kind === "line" ? c.detail : "none"}
                    strokeWidth={p.kind === "body" ? 1.4 : 1.3}
                    strokeLinejoin="round"
                    strokeLinecap="round"
                />
            ))}
        </svg>
    );
}
