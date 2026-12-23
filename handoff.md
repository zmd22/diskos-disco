# Handoff — baseline Disco 4.0.0

Release source: the commit tagged `v4.0.0`. `mq_ui` SHA-256: `f6b550ec1f4b7879dd801f2b37463b8307237bacb9d7cc709f16141f233197b2` ([record](docs/RELEASE_4.0.0.md)).

Work on dev unless explicitly directed otherwise. Verify remote heads and local changes; later commits are not part of the 4.0.0 binary. No packaging, tag, release or merge to main until the maintainer calls it.

The discfw version is developed on `dev-discfw`: start with its [progress](docs/DISCFW_PROGRESS.md) and [guide](docs/DISCFW.md).

Read [docs](docs/README.md), [workflow](docs/DEV_WORKFLOW.md), [source map](docs/SOURCE_MAP.md) and [targets](todo.md). Preserve theme identities, saved setting IDs, audio behaviour and signed-update protections. The Ring theme and Ring Now Playing layout are separate.

The release records a static MIPS build; do not infer new device-test results from documentation edits.
