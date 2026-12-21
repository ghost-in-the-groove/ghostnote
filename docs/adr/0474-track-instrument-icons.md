# 0474. An instrument icon per track

- Status: Accepted
- Date: 2026-12-21

## Context

A player may want to recognise two tracks with the same instrument at a
glance. The same choice should follow the track between the list, mixer,
inspector and other windows and survive a save and reload.

## Decision

Store an optional UTF-8 `icon` key in each native track. Omit an empty
key, which means automatic. A choice made while adding a track is part
of that insertion. A later change is one undo step with no effect on
layout or audio. The `track-icon` edit step sets or clears the key.

The app groups its existing solid silhouettes by the automatic instrument
key. Each group has one default and zero or more alternatives. Alternative
keys are stable identifiers, initially named for their SVG stems. Only
the built-in catalogue maps keys to resources. A file cannot request a
resource by path. The app checks compatibility both when offering a
choice and when applying it.

## Consequences

The file and CLI preserve a key even if a different sound makes it
inapplicable or the reader predates the icon. The interface then uses
the automatic silhouette. Restoring the instrument can restore its
previous appearance. Third-party exports are unchanged.
