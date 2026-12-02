# Infinite documentation

Start with the [overview](OVERVIEW.md), then [STATE.md](STATE.md) for what works and what is next.

| Pillar | Index | Covers |
|---|---|---|
| Engine | [engine/](engine/README.md) | audio, rendering, platforms, real-time engine |
| Panels | [panels/](panels/README.md) | 2D, 3D, piano roll, sample generator, chat and others |
| Nodes | [nodes/](nodes/README.md) | node list, scripting, parameters |
| UI and UX | [ui-ux/](ui-ux/README.md) | design tokens, kit, brand |
| Research | [research/](research/README.md) | standard, published studies, prior art |
| Plans | [plans/](plans/README.md) | work plans |
| Agents and skills | [agents/](agents/README.md) | agent rules, skills, agent surface |
| Project | [project/](project/README.md) | decisions, lifecycle, standards, releases, credits |

## Out of date

| Document | Why |
|---|---|
| [ARCHITECTURE.md](../ARCHITECTURE.md) | **Out of date.** Describes `src/main.cpp` before it was split into `src/app/`. Use [engine/ARCHITECTURE_FLOWS.md](engine/ARCHITECTURE_FLOWS.md) |
| [nodes/node_param_audit.md](nodes/node_param_audit.md) | **Out of date.** Covers 228 node types of 405 |

## Folders that stayed where they were

Code, generators or the website read these by path, so they are linked from the pillar pages instead of moved.

| Folder | Holds | Listed under |
|---|---|---|
| `ai-skills/` | skills shipped inside the app | Agents |
| `brand/` | brand book and tokens | UI and UX |
| `ci/` | hosted test notes | Engine |
| `field/`, `headless/`, `reference/` | manuals and reference pages built into the app | Nodes, Engine |
| `quality/` | metrics registry and scoreboard | Engine |
| `release/` | release protocol and notes | Project |
| `prior-art/` | prior-art notes | Research |
| `node_screenshots/`, `screenshots/`, `shots/`, `showcase/`, `ui_screenshots/` | pictures used by the manuals and the website | not indexed |

Skills used by Claude Code stay in [.claude/skills/](../.claude/skills/).
