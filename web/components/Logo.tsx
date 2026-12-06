// The Ply mark from the design canvas: two triangles on a tile.
export default function Logo({ size = 36 }: { size?: number }) {
    return (
        <svg width={size} height={size} viewBox="0 0 64 64" role="img" aria-label="Ply" style={{ display: "block", flexShrink: 0 }}>
            <rect width="64" height="64" rx="15" style={{ fill: "var(--logo-tile, #1c2421)" }} />
            <path d="M16 19.5V48h28.5Z" fill="#E6E1CF" />
            <path d="M19.5 16H48v28.5Z" fill="#8BD3AE" />
        </svg>
    );
}
