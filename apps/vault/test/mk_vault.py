#!/usr/bin/env python3
"""Generate a sample Obsidian-style vault for the index benchmark.

    test/mk_vault.py /tmp/vaultbench 500

Writes /tmp/vaultbench/vault/*.md (nested folders, frontmatter tags, wiki
links, code blocks, lists). Deterministic for a given note count.
"""
import os
import random
import sys

WORDS = (
    "paper ink note vault link graph folder search quiet reading window lamp "
    "network archive project index markdown heading paragraph sentence memory "
    "calendar morning evening winter spring walking garden kitchen letter "
    "station train river bridge stone light shadow number table field"
).split()


def paragraph(rng, count):
    return " ".join(rng.choice(WORDS) for _ in range(count)).capitalize() + "."


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "/tmp/vaultbench"
    total = int(sys.argv[2]) if len(sys.argv) > 2 else 500
    rng = random.Random(20261214)
    folders = ["Notes", "Projects", "Journal/2026", "Reference"]

    names = [f"Note {i:03d}" for i in range(total)]
    os.makedirs(os.path.join(root, "vault"), exist_ok=True)
    for folder in folders:
        os.makedirs(os.path.join(root, "vault", folder), exist_ok=True)

    tags = ["start", "project/mos", "reading", "idea", "todo", "reference", "journal"]
    for i in range(total):
        name = names[i]
        folder = folders[i % len(folders)]
        body = [f"# {name}", ""]
        if i % 7 == 0:
            body.insert(0, "---")
            body.insert(1, f"tags: [{tags[i % len(tags)]}, {tags[(i + 3) % len(tags)]}]")
            body.insert(2, "---")
        for _ in range(rng.randint(3, 7)):
            body.append(paragraph(rng, rng.randint(18, 40)))
            body.append("")
        body.append("- [ ] review this note")
        body.append("- [x] captured it")
        body.append("- a bullet with `inline code` and a #" + tags[i % len(tags)])
        body.append("")
        body.append("> " + paragraph(rng, 12))
        body.append("")
        body.append("```")
        body.append("for (int i = 0; i < 3; ++i) {")
        body.append("    printf(\"%d\\n\", i);")
        body.append("}")
        body.append("```")
        body.append("")
        for _ in range(rng.randint(2, 4)):
            other = names[rng.randrange(total)]
            if other != name:
                body.append(f"Related: [[{other}]] and [[{other}|alias]].")
        if i % 11 == 0:
            body.append(f"Missing: [[Missing note {i}]].")
        if i % 13 == 0:
            body.append("[relative](../Reference/Note 001.md).")
        body.append("")
        path = os.path.join(root, "vault", folder, name + ".md")
        with open(path, "w", encoding="utf-8", newline="\n") as handle:
            handle.write("\n".join(body))

    # today's note, so the Daily button has something
    daily = os.path.join(root, "vault", "2026-12-14.md")
    with open(daily, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("# 2026-12-14\n\n- [ ] morning pages\n\nNotes for the day.\n")

    bytes_total = sum(
        os.path.getsize(os.path.join(base, name))
        for base, _, files in os.walk(os.path.join(root, "vault"))
        for name in files
    )
    print(f"wrote {total + 1} notes, {bytes_total} bytes under {root}/vault")


if __name__ == "__main__":
    main()
