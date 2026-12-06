import { fileURLToPath } from "node:url";
import { defineConfig } from "vitest/config";

export default defineConfig({
    resolve: { alias: { "@": fileURLToPath(new URL("./", import.meta.url)) } },
    test: {
        // CSS Modules keep their source class names in tests ("lastMove"),
        // so component tests can check highlights.
        css: { include: /\.module\.css$/, modules: { classNameStrategy: "non-scoped" } },
        // Component tests opt into jsdom with a `@vitest-environment jsdom` comment.
        environment: "node",
    },
});
