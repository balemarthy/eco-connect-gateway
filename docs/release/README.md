# Public release: keeping the repo private and releasing bits

> **Update 2026-12-24:** the repository is public and stays public (decision D1 in [teaching/16](../teaching/16-content-and-ecosystem-plan.md)); all rights reserved. The allowlist export below still applies to the parts released for **reuse** under MIT. The "keep private" list now means "do not release for reuse".

**Model:** this repository is the private master. Selected parts are copied out into separate public repositories, each with its own MIT licence ([LICENSE-MIT.txt](LICENSE-MIT.txt)). Nothing becomes public by accident, because nothing is public by default.

## 1. First, check what is public today

If the GitHub repository was ever public, treat everything that was in it as already public: making it private later does not remove copies, forks or caches.

```sh
# unauthenticated request: 200 = public, 404 = private (or does not exist)
curl -s -o /dev/null -w "%{http_code}\n" https://github.com/<owner>/<repo>
```

To make it private: GitHub, repository **Settings**, **Danger Zone**, **Change visibility**. Then check the repository's current forks in the same settings area.

Note: pushes from this session (`docs/teaching/`) went to that repository. If it was public, those files were public.

## 2. The mechanism (recommended)

An **allowlist export**: a manifest says which paths go to which public repository, and a script builds a clean copy from only those paths. The copy gets a fresh history, so old commits (and anything accidentally committed in them) are never exposed.

```text
docs/release/manifest      list of bits: name, source paths, target repo, licence
tools/export-public.sh     (to write) copies only the listed paths into an empty folder,
                           adds LICENSE (MIT), adds a README, runs the checks in section 4,
                           makes one commit
```

Alternative: `git subtree split` or `git filter-repo --path <folder>` keeps the history of one folder. Use it only after reading that folder's full history for anything that must not be public.

## 3. What to release, and what to keep

| Candidate bit | Why release | Notes |
|---|---|---|
| `docs/content/` (RFC map and later articles) | it is marketing; it points at your expertise | remove links to private paths before export |
| `app/json/` (writer, parser, reading) + `tests/test_json.c` | pure C, self-contained, tests included | check includes for private headers |
| `app/proto/serial_protocol.*` + test | pure C codec, a good showcase | same |
| `app/core/gateway_fsm.*` + `tests/test_fsm.c` | small, clear | same |
| `app/registry/` | small | check dependencies |
| `docs/teaching/` selected notes | shows teaching ability | decide per note; keep paid-course material private |
| Release a **demo build recipe** (not the whole tree) | lets people try it | optional |

**Keep private:**
- mentee **solutions** (the finished W25Q driver, track missions): they are what a paid mentee should not find on GitHub;
- anything written for a client, now or later;
- unfinished drafts of content;
- the integrated firmware as a whole, unless you decide to show it in full.

## 4. Checks before every release

1. The export contains **only** manifest paths (diff the file list against the manifest).
2. No client names, no personal email addresses, no keys or tokens (search for `@`, `token`, `key`, `password`).
3. Every file in the bit compiles or builds without the private tree.
4. The bit has a `LICENSE` (copy of [LICENSE-MIT.txt](LICENSE-MIT.txt)) and a `README` saying what it is.
5. Third-party code inside the bit keeps its own licence file.
6. Links point to the public bit, not to private paths.

## 5. Licensing summary

| Where | Licence |
|---|---|
| This private repository (root [LICENSE](../../LICENSE)) | all rights reserved |
| A released bit | MIT, by the LICENSE file in that copy |
| `third_party/` code | its own licence (see `third_party/README.md`) |

The copyright line uses "Vamsi Balemarthy". **Confirm the name you want shown** before the first release.

## 6. Open decisions

- Which bits go out first (suggestion: `docs/content/` and `app/json/`).
- One repository per bit, or one public "showcase" repository holding several.
- Whether the export runs by hand or from CI.
