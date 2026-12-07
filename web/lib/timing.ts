// The legal-moves timing check (DESIGN.md, Weeks 10-11; /play/?timing).
//
// After each move Play sends (stop,) position and legalmoves, and waits
// for the reply. With "plytiming on" the worker stamps every command with
// when it arrived and when the engine began and finished it (wall-clock
// ms), so one round trip splits into:
//   in:     the page sending until the engine starts on it (message
//           passing; the worker busy with something else)
//   engine: the engine working on stop, position and legalmoves (position
//           also waits for a stopped search to end)
//   back:   the reply leaving the worker until the page handles it (the
//           page's main thread busy, e.g. re-rendering after Undo)

export interface LegalSample {
    /** Page sends -> page handles the reply. */
    rtMs: number;
    /** The engine's time on stop + position + legalmoves. */
    engineMs: number;
    /** The engine's time on position alone (waits for a stopped search) and on legalmoves alone. */
    positionMs: number;
    legalMs: number;
    inMs: number;
    /** Of inMs: the worker still running an earlier command when the page sent (0 if idle), and which. */
    busyMs: number;
    busyWith: string;
    backMs: number;
    /** A search was running and was stopped first. */
    stopped: boolean;
}

interface Stamp {
    cmd: string;
    received: number;
    start: number;
    end: number;
}

const parseStamp = (line: string): Stamp | null => {
    const m = /^plytiming (\S+) ([\d.]+) ([\d.]+) ([\d.]+)$/.exec(line);
    return m ? { cmd: m[1]!, received: Number(m[2]), start: Number(m[3]), end: Number(m[4]) } : null;
};

/** One round trip, split, from the page's send and reply times and the worker's stamps. */
export function legalSample(sentAt: number, repliedAt: number, lines: readonly string[], stopped: boolean): LegalSample {
    // This round trip's commands: those that arrived after the send (1 ms of
    // slack between the two threads' clocks).
    const ours = lines.map(parseStamp).filter((s): s is Stamp => !!s && ["stop", "position", "legalmoves"].includes(s.cmd) && s.received >= sentAt - 1);
    const legal = [...ours].reverse().find((s) => s.cmd === "legalmoves");
    const first = ours[0];
    // An earlier command still running when the page sent: the message waits
    // for it (the worker runs one command at a time); the rest of inMs is
    // the message itself.
    const earlier = lines.map(parseStamp).filter((s): s is Stamp => !!s && s.received < sentAt - 1 && s.end > sentAt);
    const busy = earlier.reduce<Stamp | null>((a, s) => (!a || s.end > a.end ? s : a), null);
    const span = (cmd: string) => ours.filter((s) => s.cmd === cmd).reduce((a, s) => a + (s.end - s.start), 0);
    const r = (x: number) => Math.round(x * 1000) / 1000;
    return {
        rtMs: r(repliedAt - sentAt),
        engineMs: r(ours.reduce((a, s) => a + (s.end - s.start), 0)),
        positionMs: r(span("position")),
        legalMs: r(span("legalmoves")),
        inMs: r(first ? first.start - sentAt : NaN),
        busyMs: r(busy ? busy.end - sentAt : 0),
        busyWith: busy?.cmd ?? "",
        backMs: r(legal ? repliedAt - legal.end : NaN),
        stopped,
    };
}

export interface Stats {
    n: number;
    median: number;
    p95: number;
    max: number;
}

/** Median, 95th percentile (nearest rank) and maximum. */
export function stats(xs: readonly number[]): Stats {
    const s = xs.filter((x) => Number.isFinite(x)).sort((a, b) => a - b);
    if (!s.length) return { n: 0, median: NaN, p95: NaN, max: NaN };
    const at = (q: number) => s[Math.min(s.length - 1, Math.ceil(q * s.length) - 1)]!;
    return { n: s.length, median: at(0.5), p95: at(0.95), max: s[s.length - 1]! };
}

/** A small seeded random number generator (mulberry32), so every run plays the same moves. */
export function seeded(seed: number): () => number {
    let a = seed >>> 0;
    return () => {
        a = (a + 0x6d2b79f5) >>> 0;
        let t = a;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}
