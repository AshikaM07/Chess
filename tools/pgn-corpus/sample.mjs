// Shared helpers for the PGN corpus samplers: splitting a PGN stream into
// games, and a seeded reservoir sample (the same seed gives the same games).

/** mulberry32: a small seeded PRNG, so samples are reproducible. */
export function rng(seed) {
    return () => {
        seed = (seed + 0x6d2b79f5) | 0;
        let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

/** Reservoir sampling (Algorithm R): k items, uniformly, from a stream of unknown length. */
export function reservoir(k, random) {
    const items = [];
    let seen = 0;
    return {
        add(item) {
            seen++;
            if (items.length < k) items.push(item);
            else {
                const j = Math.floor(random() * seen);
                if (j < k) items[j] = item;
            }
        },
        get seen() {
            return seen;
        },
        items,
    };
}

/**
 * Feeds PGN text chunks and calls onGame(text) for each complete game: a
 * game starts at a line beginning with "[Event " after movetext.
 */
export function gameSplitter(onGame) {
    let buf = "";
    let current = [];
    let inMoves = false;
    const line = (l) => {
        if (l.startsWith("[Event ") && inMoves) {
            onGame(current.join("\n").trim() + "\n");
            current = [];
            inMoves = false;
        }
        if (l.trim() && !l.startsWith("[")) inMoves = true;
        current.push(l);
    };
    return {
        push(chunk) {
            buf += chunk;
            let i;
            while ((i = buf.indexOf("\n")) >= 0) {
                line(buf.slice(0, i).replace(/\r$/, ""));
                buf = buf.slice(i + 1);
            }
        },
        end() {
            if (buf) line(buf);
            if (current.join("").trim()) onGame(current.join("\n").trim() + "\n");
        },
    };
}
