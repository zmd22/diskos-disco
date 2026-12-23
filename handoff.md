# Handoff — baseline Disco 4.0.0

Release source: the commit tagged `v4.0.0`. `mq_ui` SHA-256: `f6b550ec1f4b7879dd801f2b37463b8307237bacb9d7cc709f16141f233197b2` ([record](docs/RELEASE_4.0.0.md)).

Work on dev unless explicitly directed otherwise. Verify remote heads and local changes; later commits are not part of the 4.0.0 binary. No packaging, tag, release or merge to main until the maintainer calls it.

Disco 5 runs on discfw and is developed on `dev-discfw`: start with [how it's built](docs/DISCFW.md) and [what was done and tested](docs/DISCFW_PROGRESS.md). The rest of this page is about Disco 4.

Read [docs](docs/README.md), [workflow](docs/DEV_WORKFLOW.md), [source map](docs/SOURCE_MAP.md) and [targets](todo.md). Preserve theme identities, saved setting IDs, audio behaviour and signed-update protections. The Ring theme and Ring Now Playing layout are separate.

The release records a static MIPS build; do not infer new device-test results from documentation edits.
