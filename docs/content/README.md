# docs/content: source material for LinkedIn posts and Substack articles

These files are the **source layer**. They are not the posts. Each one collects verified evidence (RFC text, lwIP source, this firmware's real numbers) so that posts and articles can be written from it quickly and without inventing anything.

Teaching notes for mentees live in [../teaching/](../teaching/). Content files here differ in purpose: they are built around **one claim worth publishing**, and every statement carries its evidence.

## Index

| File | What it is | Status |
|---|---|---|
| [series-plan.md](series-plan.md) | The article sequence (Parts 0-4, 24 articles), source file and status for each, publishing rules | proposal, 2026-12-23 |
| [rfc-map.md](rfc-map.md) | Every enabled lwIP feature, its RFC and section, the lwIP file and function that implements it, and where this build deviates | first draft, verified 2026-12-19 |

## Shape of an article source file

1. **The claim**: the one idea the piece proves.
2. **What the RFC says**, with section numbers (quote sparingly; cite).
3. **What lwIP does**, with file and function (clickable, with line numbers).
4. **What this firmware shows**: pool sizes, memory budget, console output, `lwipopts.h` values.
5. **Where it deviates or surprises**: the hook.
6. **Raw material**: LinkedIn hook options, a Substack outline, a one-line takeaway.
7. **Verification log**: what was checked and how, and what was not.

## Rules

- RFC text is read from rfc-editor.org and **cited by number and section**, not copied into the repo.
- A claim about lwIP carries a file and function. A claim about this firmware carries a repo path or a measured number.
- Anything not verified is labelled "not verified". Nothing is presented as measured on hardware unless it was.
- Line numbers refer to the commit that was current when the file was written. They drift, so function names are given too.
