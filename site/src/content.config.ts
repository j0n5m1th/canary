import { defineCollection } from "astro:content";
import { z } from "astro/zod";
import { glob } from "astro/loaders";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const schema = z.object({
  title: z.string(),
  description: z.string().optional(),
  /** Sidebar group. */
  section: z.enum(["Start", "Pages", "Reference", "Help"]),
  /** Position within the group (ascending). */
  order: z.number(),
});

// The vendor's name never appears on the public site (test/hosting.test.ts scans the build). Repository
// documents that still mention it are cut or reworded here, not edited.
const VENDOR = /limelight/i;

/** Rewrites links to other repository files (README.md, ROADMAP.md, ../src/...) as plain text; keeps in-page and web links. Skips code fences. */
function stripRepoLinks(body: string): string {
  let fenced = false;
  return body
    .split("\n")
    .map((line) => {
      if (/^\s*(```|~~~)/.test(line)) fenced = !fenced;
      return fenced ? line : line.replace(/\[([^\]]+)\]\((?!#|https?:\/\/)[^)]*\)/g, "$1");
    })
    .join("\n");
}

type Transform = (body: string) => string;

/** A collection entry whose body is one of the repository's own Markdown files, so it never goes stale. */
function repoDoc(id: string, file: string, data: z.infer<typeof schema>, transform: Transform) {
  return {
    loader: {
    name: `repo-doc-${id}`,
    load: async ({ store, renderMarkdown, generateDigest, watcher }: any) => {
      const path = fileURLToPath(new URL(`../../${file}`, import.meta.url));
      const run = async () => {
        const body = transform(readFileSync(path, "utf8"));
        store.set({ id, data, body, digest: generateDigest(body), rendered: await renderMarkdown(body) });
      };
      await run();
      watcher?.add(path);
      watcher?.on("change", async (changed: string) => { if (changed === path) await run(); });
    },
    },
    schema,
  };
}

const nt4Api: Transform = (body) =>
  stripRepoLinks(
    body
      .replace(/^# .*\n/, "") // the page title is the heading
      .replace(/## Contents\n[\s\S]*?(?=\n## )/, "") // the sidebar's table of contents replaces it
      .replace(/Limelight-style/g, "Vendor-style")
      .replace(/a Limelight,/g, "a vision coprocessor,"),
  );

const changelog: Transform = (body) => {
  // Only released versions, newest first. The vendor's name is scrubbed from the entry that mentions it
  // (a parenthetical aside is removed, any other line that still names one is dropped), never a whole release.
  const sections = body.split(/^(?=## \[)/m).slice(1).filter((s) => !s.startsWith("## [Unreleased]"));
  const scrubbed = sections
    .join("")
    .replace(/\s*\([^()\n]*limelight[^()\n]*\)/gi, "")
    .split("\n")
    .filter((line) => !VENDOR.test(line))
    .join("\n");
  return stripRepoLinks(scrubbed).replace(/^## \[([^\]]+)\] - (.+)$/gm, "## $1 ($2)");
};

export const collections = {
  docs: defineCollection({ loader: glob({ pattern: "**/*.md", base: "./src/content/docs" }), schema }),
  nt4: defineCollection(repoDoc("nt4-api", "docs/nt4-api.md", { title: "NT4 API reference", description: "Topics Canary reads and writes, and the custom page JSON format.", section: "Reference", order: 1 }, nt4Api)),
  releaseNotes: defineCollection(repoDoc("release-notes", "CHANGELOG.md", { title: "Release notes", description: "What changed in each Canary firmware release.", section: "Reference", order: 4 }, changelog)),
};
