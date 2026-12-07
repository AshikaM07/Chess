// Getting text off the device: a download or the clipboard. Small and
// without PGN code, so any page can use it (DESIGN.md, Weeks 10-11 cuts).
import { isAndroid, nativeSave } from "@/lib/native";

/** Saves `text` as a file: the browser's download, or Android's Save as in the app. */
export function downloadText(text: string, fileName: string, type = "application/x-chess-pgn"): void {
    if (isAndroid()) {
        void nativeSave(text, fileName, type);
        return;
    }
    const url = URL.createObjectURL(new Blob([text], { type }));
    const a = document.createElement("a");
    a.href = url;
    a.download = fileName;
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
}

/** Copies `text`; false where the clipboard isn't available (insecure origin, permission). */
export async function copyText(text: string): Promise<boolean> {
    try {
        await navigator.clipboard.writeText(text);
        return true;
    } catch {
        return false;
    }
}
