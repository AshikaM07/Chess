// The website's stand-in for AppUpdate.tsx (next.config.ts swaps it in for
// every build but the Android app's): the update note is the app's only, so
// the website carries none of its text or code.
import type * as Real from "./AppUpdate";

export const useAppUpdate: typeof Real.useAppUpdate = () => null;
export const AppUpdateNote: typeof Real.AppUpdateNote = () => null;
