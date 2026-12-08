# Architecture Decision Records

One file per decision that constrains future work: `NNNN-short-title.md`,
numbered in order, never renumbered. Superseded ADRs stay, with a link to the
one that replaces them.

The folder lists them by number. `python scripts/ghostnote.py adr` prints
each one's number, status and title, read from its heading and its `Status`
line, which every ADR needs (the scripts' tests check it). No index is kept
here: ADRs written at the same time would all add their row at its end, and
their pull requests would conflict.

## Template

```markdown
# NNNN. Title

- Status: Proposed | Accepted | Superseded by NNNN
- Date: YYYY-MM-DD

## Context
What forces are at play.

## Decision
What we do.

## Consequences
What becomes easier, harder, or must be watched.
```
