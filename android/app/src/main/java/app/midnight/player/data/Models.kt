package app.midnight.player.data

/** One song in the library. [id] is the file's content URI. */
data class Track(
    val id: String,
    val title: String,
    val artist: String,
    val album: String,
    val genre: String = "",
    val durationMs: Long = 0,
    val bpm: Int? = null,
    /** Cached cover image file (embedded art or one looked up online), null when there is none yet. */
    val cover: String? = null,
    /** Cached lyrics file (embedded or from LRCLIB), null when none is known. */
    val lyrics: String? = null,
    /** 'heartbreak', 'love' or 'neutral' from the lyrics, null when they cannot tell. */
    val feeling: String? = null,
    val folder: String = "",
    val modified: Long = 0,
    val size: Long = 0,
    val replayGainDb: Double? = null,
) {
    val artistName: String get() = artist.split(';').first().trim()
    /** "A, B" for multi-artist tags written "A; B". */
    val displayArtist: String get() = artist.split(';').map { it.trim() }.filter { it.isNotEmpty() }.joinToString(", ").ifEmpty { "Unknown artist" }
}

/** One listen. [at] is in epoch seconds; [listened] and [duration] in seconds. */
data class Play(val trackId: String, val at: Long, val listened: Double, val duration: Double)

data class Playlist(val id: String, val name: String, val trackIds: List<String>, val cover: String? = null)

/** A made-for-you list: a mood mix, a Daily Mix, On Repeat or Discover. */
data class Mix(
    val id: String,
    val name: String,
    val kind: String,
    val subtitle: String,
    val trackIds: List<String>,
    val mood: String? = null,
)
