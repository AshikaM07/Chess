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
    help: [C(12, 12, 9), "M9.5 9.5a2.5 2.5 0 1 1 3.5 2.3c-.6.3-1 .9-1 1.6v.6", "M12 17h.01"],
    info: [C(12, 12, 9), "M12 11v5", "M12 8h.01"],
    user: [C(12, 8, 4), "M4 21a8 8 0 0 1 16 0"],
    close: ["M6 6l12 12", "M18 6 6 18"],
    clock: [C(12, 12, 9), "M12 7v5l3 2"],
    chevL: ["M15 18l-6-6 6-6"],
    chevR: ["M9 6l6 6-6 6"],
    first: ["M18 18l-6-6 6-6", "M7 6v12"],
    last: ["M6 6l6 6-6 6", "M17 6v12"],
    download: ["M12 4v11", "M7 10l5 5 5-5", "M5 20h14"],
    upload: ["M12 15V4", "M7 9l5-5 5 5", "M5 20h14"],
    copy: ["M9 9h11v11H9Z", "M5 15H4V4h11v1"],
    trash: ["M4 7h16", "M9 7V4h6v3", "M6 7l1 13h10l1-13"],
    refresh: ["M20 11a8 8 0 1 0-2.3 5.7", "M20 5v6h-6"],
    wifioff: ["M3 3l18 18", "M8.5 16.5a5 5 0 0 1 7 0", "M5 12.9a10 10 0 0 1 5-2.7", "M2 9a15 15 0 0 1 4.2-2.7", "M14.5 10.5a10 10 0 0 1 4.5 2.4", "M12 20h.01"],
    more: ["M5 12h.01", "M12 12h.01", "M19 12h.01"],
    play: ["M7 5v14l11-7Z"],
    analysis: ["M3 20h18", "M5 16l4-5 4 3 6-8"],
    library: ["M5 4h14v16l-7-4-7 4Z"],
    settings: ["M4 7h9", "M17 7h3", "M15 5v4", "M4 17h3", "M11 17h9", "M9 15v4"],
    home: ["M4 11l8-7 8 7", "M6 10v10h12V10"],
    shuffle: ["M3 7h3c5 0 7 10 12 10h3", "M3 17h3c2 0 3.5-1.5 4.6-3.4", "M13.4 10.4C14.5 8.5 16 7 18 7h3", "M18 4l3 3-3 3", "M18 14l3 3-3 3"],
    sun: [C(12, 12, 4), "M12 2v2", "M12 20v2", "M4.9 4.9l1.4 1.4", "M17.7 17.7l1.4 1.4", "M2 12h2", "M20 12h2", "M4.9 19.1l1.4-1.4", "M17.7 6.3l1.4-1.4"],
    moon: ["M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5Z"],
    volume: ["M4 9h4l5-4v14l-5-4H4Z", "M16.5 9a4 4 0 0 1 0 6", "M19 6.5a7.5 7.5 0 0 1 0 11"],
    search: [C(11, 11, 7), "M16 16l5 5"],
    file: ["M7 3h7l5 5v13H7Z", "M14 3v5h5"],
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
