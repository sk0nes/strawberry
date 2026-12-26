# Lyrics Manager

Open **Tools → Lyrics Manager** and choose **Scan Collection** to check the
plain and synchronized lyrics indexed for the active local collection.
Scanning is read-only. It makes no provider requests and leaves unavailable
records in the collection. **Edit Lyrics** opens Strawberry's existing editor
for eligible tracks. Saving changes there is a separate action.

## Phase 1 KDE Plasma verification

All 10 manual checks passed on KDE Plasma. The real collection scan produced
the following mutually exclusive summary counts.

| Summary group | Tracks |
| --- | ---: |
| Missing all | 493 |
| Plain only | 41 |
| Synchronized only | 58 |
| Complete | 414 |
| Protected | 0 |
| Needs review | 0 |
| Unavailable | 164 |
| **Total indexed** | **1,170** |

Of the 1,006 available tracks, 513 had at least one form of lyrics. The
filters overlap. For example, **Missing synchronized lyrics** included the
493 tracks missing both types and the 41 with plain lyrics only. Unavailable
tracks appear only under **All tracks** and **Unavailable**.

## Interpretation and limitations

- The scanner reads the collection index. It does not open audio files,
  verify sidecars on disk, or discover unindexed TXT files. External edits
  appear after Strawberry updates the index.
- Empty database-owned fields are protected because they can represent
  intentional clears. Whitespace, invalid LRC, timestamps without words,
  unknown storage codes and inconsistent storage require review.
- The summary gives unavailable records precedence, followed by records
  needing review and then protected records. The remaining groups describe
  which forms of lyrics are present. Missing lyrics alone cannot identify
  instrumental tracks.
- CUE tracks are listed separately and cannot be edited from this manager.
  Cancelling discards results, although a database query already running
  may finish. Closing the window clears the results.

## Phase 2 — Find Lyrics

Select one available track in the scan results and click **Find Lyrics…**.
This sends the track's artist, title and, when available, album and duration
to LRCLIB. Scanning and selecting rows alone never send requests. This
explicit lookup works independently of the playback provider settings.
A protected or unknown lyrics field, missing artist or title, or a recognized
placeholder such as “Unknown Artist” disables lookup. The manager checks the
indexed row again before sending the request.

The preview shows the LRCLIB record ID when supplied, returned metadata,
absolute duration difference, separate plain and synchronized availability,
and reasons for the selected match. The two tabs show the original plain text
and valid timed text. The preview never derives plain lyrics from timed lines.
Closing it clears the results. **Cancel search**, changing tracks, rescanning
or closing the manager cancels pending work. No preview writes lyrics to the
collection, tags, sidecar files or HTTP disk cache. The existing **Edit Lyrics**
action operates independently of the preview.

### KDE Plasma verification

The user reported that all 10 interactive Phase 2 checks passed on KDE Plasma
for LRCLIB lookup, recording comparison and read-only lyrics preview.
The automated lookup tests use simulated replies and an in-memory collection.

### Requests and errors

The manager follows the [LRCLIB API documentation](https://lrclib.net/docs.txt).
It uses the application's network manager and identifying User-Agent. It
requests both lyrics fields together from the v1 endpoints.

1. `GET /api/get` uses the original title and artist, optional album and the
   nearest whole second for lengths in the supported 1–3,600 second range.
2. A 404 or an uncertain or rejected non-instrumental result triggers one
   `GET /api/search` after 350 ms. Searching by title and artist without
   album or duration allows alternate releases to surface. A high-confidence
   result or an exact record marked instrumental ends the lookup immediately.
3. The search returns at most 20 candidates. The preview keeps the exact
   result, skips repeated positive LRCLIB IDs and ranks by confidence,
   preserving response order within each group. IDs identify LRCLIB records
   and have no relationship to Strawberry collection row IDs.

An empty search result differs from an HTTP, network or malformed response
error. A failed fallback leaves the original candidate available for review.
Requests have a 15-second transfer timeout and a 4 MiB response limit.
A 429 pauses further manager lookups for the server's `Retry-After` delay
plus a small random margin. If the delay is missing or invalid, the manager
uses 60 seconds plus the margin. It never retries automatically.

### How to read confidence

These labels are conservative review heuristics. They do not estimate a
probability. The strongest warning determines the final label.

- **High** requires matching normalized artist, title and album, durations
  within two seconds, compatible version markers and usable lyrics. The
  two-second threshold follows LRCLIB's documented lookup tolerance.
- **Uncertain** covers missing or different albums, missing or out-of-range
  durations, differences over two through five seconds, or a small spelling
  change in artist or title. The extra three seconds leave room for reviewing
  differences in silence or fades. Invalid timed lyrics with usable plain
  lyrics also require review.
- **Rejected** covers unreliable artist or title, substantial differences,
  conflicting version markers, duration differences over five seconds,
  instrumental results or no usable lyrics. Five seconds is a conservative
  cutoff for timed playback where a different edit can shift whole lines.
  A rejected candidate remains visible for inspection.

Text comparison uses Unicode NFKC normalization, case folding and punctuation
and whitespace normalization. This handles Japanese width variants without
transliteration. A Japanese title and its romanized spelling can therefore
be rejected even when they refer to the same recording.
For unequal artist or title strings, up to one edit per five
Unicode code points of the longer string allows review while keeping short
names strict. Fuzzy comparison is limited to 256 UTF-16 units per field to
bound work. Version markers in titles and known albums include live, remix,
remaster, instrumental and selected Japanese equivalents. Marker detection
can miss unlabelled versions or flag words used in ordinary titles. Even a
high-confidence match cannot verify a recording by audio or guarantee that
timestamps align. The shared LRC parser checks syntax and meaningful timed
content.
