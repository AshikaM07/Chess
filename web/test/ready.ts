// Helpers for the "nothing looks ready before it is" tests (PageMain): the
// page as the server sends it, before React runs it.
import type { ReactElement } from "react";
import { renderToString } from "react-dom/server";

/** The page's HTML as the server renders it, parsed. */
export function serverHtml(page: ReactElement): Document {
    return new DOMParser().parseFromString(renderToString(page), "text/html");
}

/** The page's buttons, inputs, selects and text areas (links work without React; not these). */
export function controls(root: ParentNode = document): (HTMLButtonElement | HTMLInputElement | HTMLSelectElement | HTMLTextAreaElement)[] {
    return [...root.querySelectorAll<HTMLButtonElement>("main button, main input, main select, main textarea")];
}

/** main's data-ready ("true" / "false"), or null if it has none. */
export const readyOf = (root: ParentNode = document) => root.querySelector("main")?.getAttribute("data-ready") ?? null;

/** Disabled as the browser sees it: by its own attribute or by a disabled fieldset around it. */
export const isDisabled = (el: Element) => el.matches(":disabled");
