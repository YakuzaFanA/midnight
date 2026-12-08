package app.midnight.player.taste

import app.midnight.player.data.Library
import app.midnight.player.data.Track
import java.time.LocalTime
import kotlin.random.Random

/**
 * Smart Shuffle: songs from the library that fit a list, to mix in while it plays. They share an artist or a genre
 * with the list, and are ranked by taste like the made-for-you mixes.
 */
object SmartShuffle {
    /** One suggestion for every this many songs of the list. */
    const val EVERY = 3

    fun picks(library: Library, listIds: List<String>, count: Int): List<String> {
        if (count <= 0) return emptyList()
        val tracks = library.tracks.value
        val taste = Taste(tracks, library.plays.value, System.currentTimeMillis() / 1000, library.liked.value.toSet())
        return taste.pick(candidates(taste, listIds), count, Random(System.nanoTime()), LocalTime.now().hour)
    }

    /** Songs that fit the list (same artists or genres) and are not in it, not even as another file of the same song. */
    internal fun candidates(taste: Taste, listIds: List<String>): List<Track> {
        val inList = listIds.toSet()
        val listTracks = listIds.mapNotNull { id -> taste.byId[id] }
        val inSongs = listTracks.mapNotNull { Taste.songKey(it) }.toSet()   // another file of a song in the list is that song
        val artists = listTracks.map { Taste.artistKey(it) }.filter { it.isNotEmpty() }.toSet()
        val genres = listTracks.flatMap { Moods.trackGenres(it.genre) }.toSet()
        return taste.tracks.filter { t ->
            t.id !in inList && Taste.songKey(t) !in inSongs && !taste.isTrackDisliked(t) &&
                (Taste.artistKey(t) in artists || Moods.trackGenres(t.genre).any { it in genres })
        }
    }
}
