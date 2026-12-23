---
name: bsi-skill-set
description: Use when the same kind of BioShock Infinite Engine Fix work happens a second time and you are deciding whether it belongs in a project skill, AGENTS.md, docs/ or a script; also use when creating, changing, merging or deleting anything under .agents/skills, .claude/skills or .claude/agents.
---

# Growing and pruning the project skill set

The general method is the user-level `project-skill-set` skill; read it when it is available. This
file adds what is specific to this repository.

## Where knowledge goes

| It is... | Goes to |
| --- | --- |
| a fix: symptom, RVAs, proof, off switch | `docs/fixes/<topic>.md`, listed in `docs/fixes/README.md` |
| how the game draws, or a fault of the small scene | `docs/dlaa-frame.md`, `docs/dlaa-upscaling.md` |
| another fact about the game | `docs/research.md` |
| numbers from a run in the game or on the card | `docs/validation/` |
| a rule a later edit must not break | `AGENTS.md` |
| something a script can check | `tools/check-repo.ps1` or a stand-in test |
| plans, status and handoffs | the Mind Palace, see `docs/conventions.md` |
| a repeating role | a skill here |

Promote on the second occurrence. A skill that restates facts is a second, worse `AGENTS.md`. The
"Traps" in `bsi-shaders` are the exception: each has already caused a fault, and a new shader rule has to be
held against them.

## Two trees, kept identical

1. Edit only `.agents/skills/<name>/SKILL.md`.
2. Run `tools\sync-agent-skills.ps1`; `-Check` exits 1 on drift, and `tools\check-repo.ps1` runs it.
3. Add the row to "Specialist passes" in `AGENTS.md`.
4. End every skill with a delegation prompt.

## Cap and pruning

Six or seven skills. Merge overlaps, and delete what became a check or stopped being true.

## Delegating this pass

Spawn a subagent with: "You are the skill-set reviewer for BioShock Infinite Engine Fix. Load the
`bsi-skill-set` skill, read .agents/skills, .claude/agents and AGENTS.md, and run
tools\sync-agent-skills.ps1 -Check. Report skills that restate facts, overlap, lack a trigger
sentence, are missing from AGENTS.md, or differ between the trees. Do not edit or commit."
