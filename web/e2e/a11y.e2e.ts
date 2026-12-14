// Accessibility: axe on every page (DESIGN.md, Weeks 10-11), at both
// sizes (playwright.config.ts), in the dark and the light theme. Each
// theme is chosen in Settings with the system set to the other one, so a
// colour that follows the system instead of Settings shows up. Fails on
// "serious" and "critical" findings; lesser ones are printed.
import AxeBuilder from "@axe-core/playwright";
import { expect, test, type Page } from "@playwright/test";
import { openPage } from "./helpers/ready";

const PGN = `[Event "Accessibility test"]
[White "You"]
[Black "Ply (Medium)"]
[Result "*"]

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 *
`;

async function scan(page: Page, what: string) {
    const { violations } = await new AxeBuilder({ page }).withTags(["wcag2a", "wcag2aa", "wcag21a", "wcag21aa", "best-practice"]).analyze();
    const where = (n: (typeof violations)[number]["nodes"][number]) => {
        const data = n.any[0]?.data as { contrastRatio?: number; fgColor?: string; bgColor?: string; expectedContrastRatio?: string } | undefined;
        const contrast = data?.contrastRatio ? ` [${data.fgColor} on ${data.bgColor}: ${data.contrastRatio}, needs ${data.expectedContrastRatio}]` : "";
        return `${n.target.join(" ")}${contrast}`;
    };
    const lines = violations.map((v) => `${v.impact}: ${v.id} (${v.nodes.length}×) ${v.help} — ${v.nodes.slice(0, 4).map(where).join(" | ")}`);
    if (lines.length) console.log(`${what}:\n  ${lines.join("\n  ")}`);
    const bad = violations.filter((v) => v.impact === "serious" || v.impact === "critical").map((v) => `${v.id}: ${v.help}`);
    expect.soft(bad, `${what}: serious or critical axe findings`).toEqual([]);
}

// Reduced motion emulated (run 48131826026: axe measured Home's buttons
// mid-fade, as they came alive, and reported a contrast failure). Under
// reduced motion the app has no fades, so axe sees the page as it rests.
test.use({ reducedMotion: "reduce" });

test("reduced motion: the not-ready dimming has no fade", async ({ page }) => {
    for (const path of ["/", "/play/"]) {
        await openPage(page, path);
        const fades = await page.evaluate(() =>
            [...document.querySelectorAll("main button, main input, main select, main textarea, [aria-label^='Chess board']")]
                .map((el) => getComputedStyle(el).transitionDuration)
                .filter((d) => d.split(",").some((x) => parseFloat(x) > 0)),
        );
        expect(fades, `${path}: elements still fading under reduced motion`).toEqual([]);
    }
});

for (const theme of ["dark", "light"] as const) {
    test.describe(`${theme} theme`, () => {
        test.beforeEach(async ({ page }) => {
            await page.emulateMedia({ colorScheme: theme === "dark" ? "light" : "dark" });
            await openPage(page, "/settings/");
            await page.getByRole("radiogroup", { name: "Theme" }).getByRole("radio", { name: theme === "dark" ? "Dark" : "Light" }).click();
            await expect(page.locator("html")).toHaveAttribute("data-theme", theme);
        });

        test("Home, Settings, Saved (empty), About", async ({ page }) => {
            await scan(page, `Settings (${theme})`);
            for (const [path, name] of [["/", "Home"], ["/saved/", "Saved, empty"], ["/about/", "About"]] as const) {
                await openPage(page, path);
                await expect(page.locator("html")).toHaveAttribute("data-theme", theme);
                await scan(page, `${name} (${theme})`);
            }
        });

        test("Play, the game-over modal, and a saved game", async ({ page }) => {
            await openPage(page, "/play/");
            await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
            await scan(page, `Play (${theme})`);
            await page.getByRole("button", { name: "Resign" }).click();
            await expect(page.getByRole("dialog")).toBeVisible();
            await scan(page, `Game-over modal (${theme})`);
            await openPage(page, "/saved/");
            await expect(page.getByText(/1 game/)).toBeVisible();
            await scan(page, `Saved, one game (${theme})`);
        });

        test("Import PGN and Analysis", async ({ page }) => {
            await openPage(page, "/analysis/");
            await page.getByLabel("PGN text").fill("1. e4 e5 2. Ke5 *");
            await expect(page.getByRole("status").filter({ hasText: /Line 1/ })).toBeVisible({ timeout: 30_000 });
            await scan(page, `Import PGN with an error (${theme})`);
            await page.getByLabel("PGN text").fill(PGN);
            await page.getByRole("button", { name: "Analyse game" }).click({ timeout: 30_000 });
            await expect(page.getByRole("meter", { name: "Evaluation, White's point of view" }).first()).not.toHaveAttribute("aria-valuetext", "no evaluation yet", { timeout: 30_000 });
            await scan(page, `Analysis (${theme})`);
        });
    });
}
