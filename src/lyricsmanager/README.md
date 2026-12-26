# Lyrics Manager — Phase 1

Open **Tools → Lyrics Manager** and choose **Scan Collection** to check the
plain and synchronized lyrics indexed for the active local collection.
Scanning is read-only. It makes no provider requests and leaves unavailable
records in the collection. **Edit Lyrics** opens Strawberry's existing editor
for eligible tracks. Saving changes there is a separate action.

## KDE Plasma verification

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
