// The website's stand-in for lib/native.ts (DESIGN.md, "The Android app"):
// the same exports, doing nothing. next.config.ts points "@/lib/native" here
// in every build but the Android app's, so the bridge's code isn't in the
// website's bundles. Turbopack kept the whole module even where only
// isAndroid() was used, and its ~1 KB put Play over its first-load budget
// (run 47889863735). Tests and the Android build use the real module.
import type * as Native from "./native";

export const APP_NOTE: typeof Native.APP_NOTE = "Saved games are stored in the app. Export them before uninstalling.";
export const isAndroid: typeof Native.isAndroid = () => false;
export const onNative: typeof Native.onNative = () => () => {};
export const sendNative: typeof Native.sendNative = () => false;
export const resetNativeForTests: typeof Native.resetNativeForTests = () => {};
export const nativeSave: typeof Native.nativeSave = async () => "failed";
export const subscribeUpdate: typeof Native.subscribeUpdate = () => () => {};
export const getUpdate: typeof Native.getUpdate = () => null;
export const getServerUpdate: typeof Native.getServerUpdate = () => null;
export const connectNative: typeof Native.connectNative = () => {};
export const subscribeAway: typeof Native.subscribeAway = () => () => {};
export const getAway: typeof Native.getAway = () => false;
export const getServerAway: typeof Native.getServerAway = () => false;
export const pauseCount: typeof Native.pauseCount = () => 0;
export type NativePort = Native.NativePort;
export const NativeWorker: typeof Native.NativeWorker = class {
    constructor() {
        throw new Error("the Android bridge isn't in the website's build");
    }
} as unknown as typeof Native.NativeWorker;
