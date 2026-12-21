import { getCollection, type CollectionEntry } from "astro:content";

export type Section = "Start" | "Pages" | "Reference" | "Help";
export const SECTIONS: Section[] = ["Start", "Pages", "Reference", "Help"];

export interface DocLink { title: string; href: string; section: Section; order: number; description?: string }

type AnyDoc = CollectionEntry<"docs"> | CollectionEntry<"nt4"> | CollectionEntry<"releaseNotes">;

export async function allDocs(): Promise<{ entry: AnyDoc; link: DocLink }[]> {
  const entries: AnyDoc[] = [
    ...(await getCollection("docs")),
    ...(await getCollection("nt4")),
    ...(await getCollection("releaseNotes")),
  ];
  return entries.map((entry) => ({
    entry,
    link: { title: entry.data.title, href: `/docs/${entry.id}/`, section: entry.data.section, order: entry.data.order, description: entry.data.description },
  }));
}

/** Pages that are built from code, not from Markdown. */
export const extraDocs: DocLink[] = [
  { title: "Built-in pages", href: "/docs/built-in-pages/", section: "Pages", order: 1, description: "The pages Canary shows with no setup." },
  { title: "Widget reference", href: "/docs/widgets/", section: "Pages", order: 3, description: "Every widget kind a custom page can use, with its default size." },
];

let links: Promise<DocLink[]> | undefined;
/** Every docs page in sidebar order. Computed once per build, not once per page. */
export function docLinks(): Promise<DocLink[]> {
  return (links ??= allDocs().then((docs) =>
    [...docs.map((d) => d.link), ...extraDocs].sort((a, b) => SECTIONS.indexOf(a.section) - SECTIONS.indexOf(b.section) || a.order - b.order),
  ));
}
