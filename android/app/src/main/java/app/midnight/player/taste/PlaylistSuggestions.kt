package app.midnight.player.taste

import app.midnight.player.data.Track
import kotlin.random.Random

/** Songs to add to a playlist, as in Spotify's "Recommended songs": ones that fit what is already in it, ranked by taste. */
object PlaylistSuggestions {
    /**
     * Up to [count] song ids not in the list (not even as another file of a song in it). Songs sharing an artist or a
     * genre with the list come first; a short or empty list is filled up from the whole library. A new [seed] gives
     * a new set (the Refresh button).
     */
    fun suggest(taste: Taste, listIds: List<String>, count: Int, seed: Long, hour: Int): List<String> {
        val fitting = SmartShuffle.candidates(taste, listIds)
        val rng = Random(seed)
        val picked = taste.pick(fitting, count, rng, hour, reserveExplore = false)
        if (picked.size >= count) return picked
        val inList = listIds.toSet() + picked
        val inSongs = (listIds + picked).mapNotNull { taste.byId[it] }.mapNotNull { Taste.songKey(it) }.toSet()
        val rest = taste.tracks.filter { t: Track ->
            t.id !in inList && Taste.songKey(t) !in inSongs && !taste.isTrackDisliked(t)
        }
        return picked + taste.pick(rest, count - picked.size, rng, hour, reserveExplore = false)
    }
}
