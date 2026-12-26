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
- CUE tracks are listed separately. **Edit Lyrics** is disabled for them.
  Cancelling discards results, although a database query already running
  may finish. Closing the window clears the results.

## Phase 2 — Find Lyrics

Select one available track in the scan results and click **Find Lyrics…**.
This sends artist and title to the selected sources. LRCLIB also receives
album and duration when available. Scanning and selecting rows alone never
send requests. See Phase 3.5 below for provider eligibility and search order.
A protected or unknown lyrics field, missing artist or title, or a recognized
placeholder such as “Unknown Artist” disables lookup. The manager checks the
indexed row again before sending the request.

The preview shows the LRCLIB record ID when supplied, returned metadata,
absolute duration difference, separate plain and synchronized availability,
and reasons for the selected match. The two tabs show the original plain text
and valid timed text. The preview never derives plain lyrics from timed lines.
Closing it clears the results. **Cancel search**, changing tracks, rescanning
or closing the manager cancels a pending search. Lookup and preview alone
leave the collection, tags, sidecar files and HTTP disk cache unchanged.
**Edit Lyrics** operates independently of the preview.

### KDE Plasma verification

The user reported that all 10 interactive Phase 2 checks passed on KDE Plasma
for LRCLIB lookup, recording comparison and read-only lyrics preview.
The automated lookup tests use simulated replies and an in-memory collection.

### LRCLIB requests and errors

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

### How to read LRCLIB confidence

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

## Phase 3 — Save reviewed lyrics

1. Choose a recording and review its metadata, confidence reasons and text.
2. Check **Plain lyrics**, **Synchronized lyrics** or both. The dialog selects
   usable fields that are missing from the collection. Changing candidates
   resets the choices for the new recording.
3. Click **Save Lyrics**. An uncertain match requires a second confirmation
   that defaults to **No**. Rejected and instrumental results cannot be saved.

**Collection database** is the only enabled destination. Each CUE track has
its own database row. The save leaves audio files and sidecars untouched,
including when playback is configured to save lyrics to tags. Database lyrics
take precedence when the collection watcher reindexes a track. Back up the
collection database to keep these lyrics when moving to another profile.

Strawberry's existing tag writer and LRC editor can replace existing content.
They would need conditional writes and recovery for failures between a file
write and an index update before the manager can offer those destinations.

### Safety and refresh

- The service checks the recording and LRC again, verifies local media
  availability, compares indexed size and modification time when known and
  checks the CUE sheet or synchronized sidecar as applicable. These filesystem
  checks happen before the database transaction. They cannot lock out external
  edits or identify a replacement with identical metadata.
- The transaction compares the reviewed row, URL, start position, CUE path,
  source, file metadata, artist, title, album, duration, both lyrics fields
  and their storage owners. A reused row ID with different identity fails.
  The index has no generation number for an identical delete and reinsert.
- One conditional update fills only SQL NULL or empty fields with no owner.
  Existing lyrics, deliberate clears and ambiguous states stay protected.
  Both selected fields commit together after verification. A conflict or
  failure leaves neither field partially saved. Closing the preview after
  submitting a save does not cancel that write.
- The manager reports the result below the table. Successful saves refresh
  the affected row, counts, filters and linked playlist items through
  `SongsLyricsChanged`. A track may leave the current filter. For a conflict,
  update the collection if needed and review the latest entry again.

### Phase 3 interactive verification

The user reported that Phase 3 worked normally during interactive testing.

## Phase 3.5 — Choosing a source

**Automatic** starts with LRCLIB when enabled, then follows the remaining
enabled providers in playback order unless you change **Provider order…**.
The manager stores its own order and **Prefer synchronized lyrics** under
`LyricsManager` in the active profile. The source selector starts on Automatic
in a new window. Reopen the manager and scan again to refresh the provider list
after changing global settings. Each new provider dispatch checks eligibility.

- If only one field is missing, Automatic looks for that type. If both are
  missing, the checkbox chooses which type to try first. Plain-only sources
  are skipped when only synchronized lyrics are missing.
- The first non-rejected result of the requested type stops Automatic.
  If the manager has plain text and still wants timed lyrics, it tries only
  remaining synchronized sources. Other candidates stay available for review.
- Choose an individual source to limit the lookup to it. **All eligible
  providers** checks each eligible provider once in sequence for the selected
  track, even if the first result is suitable. Each contacted service receives
  the query. LRCLIB can make its own second request as described above.
- The preview ranks by confidence and preserves provider order for ties.
  Missing fields show as **Unknown**. Matching text across providers after
  whitespace normalization is flagged in the reasons. Separate rows retain
  their attribution. A save always uses fields from one selected candidate.
  Source names and IDs are preview details and are discarded on close.

### Provider capabilities

This table describes the implementations registered in `Application`.
Service uptime and external maintenance status were not tested. HTML lookup
depends on current page structure. An empty parse can look like no results.

| Source | Plain | Timed | Recording evidence | Duration | Lookup | Login | Manager cancellation | Manager support |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| LrcLib (LRCLIB) | Yes | Yes | ID, artist, title, album, instrumental flag when returned | Yes | Exact and up to 20 alternatives | None | Abort reply, stop fallback, discard stale parsing | Enabled if configured |
| Lyrics.ovh | Yes | No | None | No | Single JSON response | None | Abort reply | Enabled if configured |
| songlyrics.com | Yes | No | None | No | Single HTML page | None | Abort reply, discard stale parsing | Enabled if configured |
| elyrics.net | Yes | No | None | No | Single HTML page | None | Abort reply, discard stale parsing | Enabled if configured |
| letras.mus.br | Yes | No | Resolved page title when supplied | No | Single HTML page with title check | None | Abort reply, discard stale parsing | Enabled if configured |
| azlyrics.com | Yes | No | None | No | Single HTML page | None | No native per-search abort | Excluded because the parser's page marker explicitly disallows third-party provider use |
| Genius | Yes | No | Artist and title | No | Multiple hits followed by page requests | OAuth and client credentials | No native per-search abort | Deferred because one search can start concurrent page requests and authentication errors can clear the shared session |

The [LRCLIB limits](https://lrclib.net/docs.txt) vary by client and IP.
The identified-client allowance is approximately 90 requests per minute
and can change. Other adapters have no verified numerical quota in the
repository. The manager sends one request at a time, observes HTTP 429 per
source and does not retry that source automatically. The additional providers
use a 15-second deadline, a 4 MiB incoming data guard and no HTTP disk cache.
HTML parsing shares Strawberry's 6,000-character result limit.

### Matching, cancellation and playback

`LyricsLookup` uses the application registry and unique search IDs. It owns
the sequence, delegates to `LrcLibLookup` or the existing single-request
provider and observes only the relevant reply. Playback continues to use
`LyricsFetcher` and its independent provider ordering and timeouts. Cancelling
invalidates pending transitions and disconnects the active result handler.
Scanning, local import and saving do not trigger a provider search.

Only returned evidence is compared. A plain-text source without artist,
title, album or duration cannot verify the recording. Such results are
**Uncertain** and require confirmation. A conflicting returned title or
version can still cause rejection with no artist. LRCLIB retains its stricter
artist and title requirements. Matching text never increases confidence.

### Local review

Select an eligible track with a missing field and choose **Import lyrics**.
Open a TXT or LRC file (up to 1 MiB) or paste plain or timestamped text.
The shared editor validation checks encoding, control characters and LRC
syntax. The manager also requires meaningful timed lines. These sources have
no recording evidence, so they require confirmation. The same database
transaction and protection rules apply. No import writes back to the source.

### Phase 3.5 verification and remaining limitations

The user manually verified provider selection, matching and preview. This
testing partially verified live provider compatibility. Coverage did not
extend to every supported provider.

Automated tests covered database persistence and local import with temporary
collections and disposable files. Dedicated manual checks for those workflows
and a full interactive regression pass remain deferred. The regression suites
use mocked provider replies, so they cannot establish current site availability
or detect changes to live HTML pages.

LRCLIB is the only supported online source for synchronized lyrics. Saves
remain database-only, and the database does not retain provider attribution.
