package app.midnight.player.data

import kotlin.math.abs

private const val DURATION_SLACK_MS = 1500L

private fun norm(s: String) = s.trim().lowercase()

/**
 * Finds songs that moved: a track that disappeared ([gone]) and a new one ([added]) that is the same file under a
 * new id (the folder was removed and added again, a parent folder was picked, the storage path changed).
 * Returns old id -> new id. Only safe matches are returned: same size, title and artist and a duration within 1.5 s;
 * when several new songs fit, the album must match too. Anything still ambiguous is skipped, and no id appears twice.
 */
fun matchMoved(gone: List<Track>, added: List<Track>): Map<String, String> {
    if (gone.isEmpty() || added.isEmpty()) return emptyMap()
    val bySize = added.groupBy { it.size }
    val pick = HashMap<String, String>()
    for (g in gone) {
        if (g.size <= 0L || g.title.isBlank()) continue
        val title = norm(g.title); val artist = norm(g.artist)
        var cands = bySize[g.size].orEmpty().filter {
            norm(it.title) == title && norm(it.artist) == artist && abs(it.durationMs - g.durationMs) <= DURATION_SLACK_MS
        }
        if (cands.size > 1) cands = cands.filter { norm(it.album) == norm(g.album) }
        if (cands.size == 1) pick[g.id] = cands[0].id
    }
    // One-to-one: an old id claimed twice, or a new id claimed by two old ids, is ambiguous and dropped
    val oldCount = gone.groupingBy { it.id }.eachCount()
    val newCount = pick.values.groupingBy { it }.eachCount()
    return pick.filter { (old, new) -> oldCount[old] == 1 && newCount[new] == 1 }
}
