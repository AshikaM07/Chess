// Stroke icons from the Ply design canvas (24x24 grid, 1.75 stroke).
const C = (x: number, y: number, r: number) => `M${x} ${y - r}a${r} ${r} 0 1 1 0 ${2 * r}a${r} ${r} 0 1 1 0-${2 * r}Z`;

const PATHS = {
    undo: ["M9 14 4 9l5-5", "M4 9h10.5a5.5 5.5 0 0 1 0 11H11"],
    flip: ["M7 20V4", "M3 8l4-4 4 4", "M17 4v16", "M13 16l4 4 4-4"],
    eye: ["M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12Z", C(12, 12, 3)],
    eyeoff: [
        "M3 3l18 18",
        "M10.6 6.1A10.6 10.6 0 0 1 12 6c6.5 0 10 6 10 6a17 17 0 0 1-3.1 3.9",
        "M6.6 6.6C3.7 8.4 2 12 2 12s3.5 7 10 7a9.7 9.7 0 0 0 5.4-1.6",
        "M9.9 9.9a3 3 0 0 0 4.2 4.2",
    ],
    flag: ["M5 21V4", "M5 4h12l-2.5 4L17 12H5"],
    plus: ["M12 5v14", "M5 12h14"],
    info: [C(12, 12, 9), "M12 11v5", "M12 8h.01"],
    user: [C(12, 8, 4), "M4 21a8 8 0 0 1 16 0"],
    close: ["M6 6l12 12", "M18 6 6 18"],
    clock: [C(12, 12, 9), "M12 7v5l3 2"],
    chevL: ["M15 18l-6-6 6-6"],
    chevR: ["M9 6l6 6-6 6"],
    check: ["M5 12.5l4.5 4.5L19 7"],
    cpu: ["M13 3 5 14h6l-1 7 8-11h-6Z"],
    code: ["M8 7l-5 5 5 5", "M16 7l5 5-5 5", "M13.5 4l-3 16"],
} as const;

export type IconName = keyof typeof PATHS;

export default function Icon({ name, size = 24 }: { name: IconName; size?: number }) {
    return (
        <svg
            width={size}
            height={size}
            viewBox="0 0 24 24"
            aria-hidden="true"
            style={{ display: "block", flexShrink: 0, fill: "none", stroke: "currentColor", strokeWidth: 1.75, strokeLinecap: "round", strokeLinejoin: "round" }}
        >
            {PATHS[name].map((d) => (
                <path key={d} d={d} />
            ))}
        </svg>
    );
}
