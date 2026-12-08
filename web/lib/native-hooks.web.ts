// The website's stand-in for lib/native-hooks.ts (next.config.ts): the app is
// never in the background on the website, so nothing happens.
import type * as Hooks from "./native-hooks";

export const useAway: typeof Hooks.useAway = () => false;
export const usePausedClock: typeof Hooks.usePausedClock = () => {};
