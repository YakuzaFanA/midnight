package app.midnight.player.taste

import app.midnight.player.data.Track

/** Mood rules ported from the desktop engine (engine/taste.py). */
object Moods {
    data class Profile(val genres: List<String>, val bpm: IntRange, val exclude: List<String> = emptyList())

    val ALL: Map<String, Profile> = linkedMapOf(
        "calm" to Profile(listOf("ambient", "acoustic", "classical", "jazz", "lofi", "lo-fi", "chill", "folk", "piano", "instrumental", "areas & towns", "cutscenes", "soundtrack", "new age"), 40..100),
        "energetic" to Profile(listOf("rock", "metal", "punk", "edm", "dance", "electronic", "house", "techno", "hip-hop", "hip hop", "rap", "trance", "bosses", "j-rock", "k-pop", "anime"), 120..220, listOf("post-rock", "soft rock")),
        "focus" to Profile(listOf("ambient", "instrumental", "classical", "lofi", "lo-fi", "electronic", "post-rock", "areas & towns", "dungeons", "video game music", "soundtrack", "jazz fusion"), 70..125),
        "late_night" to Profile(listOf("r&b", "rnb", "soul", "synthwave", "trip-hop", "downtempo", "jazz", "city pop", "jazz fusion", "boogie", "smooth jazz", "neo soul"), 60..110),
        "romance" to Profile(listOf("romance", "romantic", "r&b", "rnb", "soul", "neo-soul", "neo soul", "bossa nova", "bolero", "slow jam", "quiet storm", "smooth jazz", "city pop"), 55..105, listOf("rap", "hip hop", "hip-hop", "funk")),
        "love_songs" to Profile(listOf("love", "love song", "love songs", "ballad", "soft rock", "r&b", "rnb", "soul", "motown", "doo-wop", "adult contemporary", "acoustic", "city pop", "j-pop"), 60..115, listOf("rap", "hip hop", "hip-hop", "funk")),
        "bedroom_pop" to Profile(listOf("bedroom pop", "dream pop", "indie pop", "lo-fi", "lofi", "chillwave", "shoegaze", "synth-pop", "synth pop", "indie", "alternative"), 70..120),
        "heartbreak" to Profile(listOf("heartbreak", "sad", "emo", "blues", "ballad", "slowcore"), 50..100),
        "chill_pop" to Profile(listOf("chill pop", "chill", "soft pop", "indie pop", "synth-pop", "synth pop", "alt-pop", "alt pop", "electropop", "pop", "city pop", "j-pop", "k-pop", "anime", "asian music"), 75..118, listOf("dance pop", "hyperpop", "pop punk", "power pop")),
        "feel_good" to Profile(listOf("feel good", "funk", "disco", "nu-disco", "nu disco", "motown", "reggae", "ska", "afrobeat", "dance pop", "indie pop", "pop", "soul", "city pop", "boogie", "j-pop", "k-pop", "jazz fusion"), 100..145),
        "workout" to Profile(listOf("workout", "gym", "fitness", "edm", "dance", "electronic", "house", "techno", "trance", "trap", "dubstep", "drum and bass", "dnb", "hip-hop", "hip hop", "rap", "hard rock", "metal", "punk", "bosses", "j-rock", "k-pop"), 125..220, listOf("post-rock", "soft rock")),
        "rainy_day" to Profile(listOf("rainy", "rainy day", "ambient", "acoustic", "folk", "indie folk", "jazz", "piano", "chamber pop", "singer-songwriter", "trip-hop", "downtempo", "slowcore", "cutscenes", "areas & towns", "city pop"), 50..98),
        "road_trip" to Profile(listOf("road trip", "classic rock", "heartland rock", "southern rock", "folk rock", "indie rock", "alt-rock", "alternative", "americana", "country rock", "pop rock", "synthwave", "rock", "city pop", "jazz fusion", "boogie", "alternative rock", "album rock", "country"), 95..148, listOf("post-rock", "death metal", "black metal")),
    )

    fun label(mood: String) = mood.split('_').joinToString(" ") { w -> w.replaceFirstChar { it.uppercase() } }

    const val THRESHOLD = 0.6
    const val ENERGY_BPM = 125
    private const val LYRIC_SHARE = 0.15
    private const val LYRIC_LINES = 4

    val HEARTBREAK_CUES = listOf("broken heart", "heartbreak", "tears", "cry", "crying", "cried", "goodbye", "lonely", "alone",
        "miss you", "missing you", "without you", "let you go", "let me go", "walk away", "left me", "leave me",
        "you left", "gone", "hurt", "hurts", "pain", "lost you", "never again", "apart", "forget you",
        "move on", "moved on", "used to love", "no longer", "over you", "get over")
    val LOVE_CUES = listOf("love you", "i love", "in love", "my baby", "darling", "honey", "sweetheart", "kiss", "hold you", "hold me",
        "forever", "together", "my heart", "beautiful", "you and me", "by my side", "dance with me", "need you", "want you")
    val SOFT_GENRES = listOf("ambient", "acoustic", "classical", "folk", "indie folk", "singer-songwriter", "ballad", "lofi", "lo-fi",
        "piano", "new age", "slowcore", "soft rock", "bedroom pop", "dream pop", "smooth jazz", "jazz",
        "cutscenes", "areas & towns", "soundtrack", "bossa nova")
    private val INSTRUMENTAL_GENRES = listOf("instrumental", "jazz", "jazz fusion", "soundtrack", "cutscenes", "areas & towns", "bosses",
        "dungeons", "classical", "ambient", "video game music")
    private val GENRE_ALIASES = mapOf(
        "électronique" to "electronic", "electro" to "electronic", "alternatif et indé" to "alternative",
        "bandes originales de films" to "soundtrack", "films" to "soundtrack", "jpop" to "j-pop", "kpop" to "k-pop",
        "hip-hop" to "hip hop", "rock pop" to "pop rock", "r&b/soul" to "r&b",
    )
    private val SOFT_TITLE = Regex("acoustic|ballad|piano|unplugged")

    private fun cueRegex(cues: List<String>) =
        Regex("(?<![a-z])(?:" + cues.joinToString("|") { Regex.escape(it) } + ")(?![a-z])")
    private val HEARTBREAK_RE = cueRegex(HEARTBREAK_CUES)
    private val LOVE_RE = cueRegex(LOVE_CUES)
    private val wordRes = HashMap<String, Regex>()

    fun trackGenres(genre: String?): List<String> {
        val raw = (genre ?: "").trim().lowercase()
        if (raw.isEmpty()) return emptyList()
        return raw.split(Regex("[;,/]+")).map { it.trim() }.filter { it.isNotEmpty() }
            .map { GENRE_ALIASES[it] ?: it }.distinct()
    }

    private fun hasWord(text: String, word: String): Boolean {
        val re = wordRes.getOrPut(word) { Regex("(?<![a-z0-9])" + Regex.escape(word) + "(?![a-z0-9])") }
        return re.containsMatchIn(text)
    }

    fun genreMatches(genre: String?, words: List<String>, exclude: List<String> = emptyList()): Boolean {
        val g = trackGenres(genre).joinToString("; ")
        if (exclude.any { hasWord(g, it) }) return false
        return words.any { hasWord(g, it) }
    }

    /** 'heartbreak', 'love' or 'neutral' from a song's words; null when they cannot tell (too short, or not English). */
    fun lyricFeeling(text: String?): String? {
        val clean = Regex("""\[[^\]]*]""").replace(text ?: "", "").lowercase()
        val lines = clean.lines().map { it.trim() }.filter { it.isNotEmpty() }
        val letters = clean.filter { it.isLetter() }
        if (lines.size < 8 || letters.count { it.code < 128 } < 0.6 * letters.length) return null
        val sad = lines.count { HEARTBREAK_RE.containsMatchIn(it) }
        val love = lines.count { LOVE_RE.containsMatchIn(it) }
        if (sad >= LYRIC_LINES && sad >= LYRIC_SHARE * lines.size && sad >= love) return "heartbreak"
        if (love >= LYRIC_LINES && love >= LYRIC_SHARE * lines.size && love > sad) return "love"
        return "neutral"
    }

    /** 'heartbreak' when the title says so (for songs without lyrics); never for instrumentals. */
    fun titleFeeling(t: Track): String? {
        if (genreMatches(t.genre, INSTRUMENTAL_GENRES)) return null
        val title = Regex("""[(\[][^)\]]*[)\]]""").replace(t.title, "").lowercase()
        return if (HEARTBREAK_RE.containsMatchIn(title)) "heartbreak" else null
    }

    /** 0.6 for a matching genre, 0.4 for a tempo in range; a known tempo outside the range rules the mood out.
     *  Heartbreak and love songs listen to the lyrics first; energetic also takes fast songs that are not soft or sad. */
    fun score(t: Track, mood: String): Double {
        val p = ALL.getValue(mood)
        val bpm = t.bpm
        val feeling = t.feeling ?: if (mood == "heartbreak") titleFeeling(t) else null
        val title = t.title.lowercase()
        if (mood == "heartbreak" && feeling != null) return if (feeling == "heartbreak") 1.0 else 0.0
        if ((mood == "love_songs" || mood == "romance") && feeling == "heartbreak") return 0.0
        // Lyrics we can read that are about something else (a movie theme, a party): not a love song
        if ((mood == "love_songs" || mood == "romance") && feeling == "neutral") return 0.0
        // Instrumentals (jazz fusion, soundtracks...) have no words to be in love with: a City Pop tag on an
        // instrumental album (The Rainbow Goblins) does not make it a love song
        if ((mood == "love_songs" || mood == "romance") && feeling != "love" && genreMatches(t.genre, INSTRUMENTAL_GENRES)) return 0.0
        if (mood == "love_songs" && feeling == "love") return if (bpm == null || (bpm >= p.bpm.first && bpm <= p.bpm.last * 1.15)) 1.0 else 0.0
        if ((mood == "energetic" || mood == "workout") && SOFT_TITLE.containsMatchIn(title)) return 0.0
        if (bpm != null && bpm !in p.bpm) return 0.0
        var genre = if (genreMatches(t.genre, p.genres, p.exclude)) 0.6 else 0.0
        if ((mood == "energetic" || mood == "workout") && genre == 0.0 && bpm != null && bpm >= maxOf(p.bpm.first, ENERGY_BPM) &&
            feeling != "heartbreak" && !genreMatches(t.genre, SOFT_GENRES) && !genreMatches(t.genre, p.exclude)
        ) {
            genre = if (mood == "energetic") 0.6 else 0.0
        }
        return genre + if (bpm != null) 0.4 else 0.0
    }

    fun inMood(t: Track, mood: String) = score(t, mood) >= THRESHOLD

    /** The rip's own tags; real soundtracks (Deltarune, Undertale) stay. */
    private val GAME_GENRES = listOf("areas & towns", "dungeons", "cutscenes", "bosses", "jingles & fanfares")
    private val GAME_FOLDER = Regex("""ocarina of time|\((?:game )?rips?\)|in-game sequences""", RegexOption.IGNORE_CASE)
    private val STEM = Regex("""_model_|_\((?:vocals|instrumental|no vocals)\)\s*$|\((?:drums|bass|other|no vocals)\)\s*$""", RegexOption.IGNORE_CASE)

    /** The file's path as a readable string: content URIs keep it percent-encoded ("primary%3AMusic%2F..."). */
    private fun pathOf(id: String) = try { java.net.URLDecoder.decode(id.replace("+", "%2B"), "UTF-8") } catch (e: Exception) { id }

    /** Music ripped from a game: tagged with a game-music genre, or in a game-rip folder. */
    fun isGameRip(t: Track): Boolean =
        genreMatches(t.genre, GAME_GENRES) || GAME_FOLDER.containsMatchIn(pathOf(t.id).substringBeforeLast('/', ""))

    /** A part split off a song by a vocal remover (Ultimate Vocal Remover names them ..._model_..._(Vocals)). */
    fun isStem(t: Track): Boolean {
        val name = pathOf(t.id).substringAfterLast('/').substringBeforeLast('.')
        return STEM.containsMatchIn(name) || STEM.containsMatchIn(t.title)
    }

    fun daypart(hour: Int) = when (((hour % 24) + 24) % 24) {
        in 5..11 -> "morning"
        in 12..17 -> "afternoon"
        in 18..21 -> "evening"
        else -> "night"
    }

    fun defaultTimeMoods(hour: Int): Pair<String, String> = when (daypart(hour)) {
        "morning" -> "calm" to "focus"
        "afternoon" -> "energetic" to "focus"
        "evening" -> "calm" to "late_night"
        else -> "late_night" to "calm"
    }

    val TIME_MOOD_EXTRAS = mapOf(
        "morning" to listOf("feel_good", "chill_pop", "road_trip", "rainy_day", "bedroom_pop", "love_songs", "romance", "energetic", "late_night", "heartbreak", "workout"),
        "afternoon" to listOf("feel_good", "road_trip", "workout", "chill_pop", "bedroom_pop", "love_songs", "rainy_day", "romance", "calm", "late_night", "heartbreak"),
        "evening" to listOf("romance", "love_songs", "chill_pop", "rainy_day", "bedroom_pop", "heartbreak", "feel_good", "road_trip", "focus", "energetic", "workout"),
        "night" to listOf("romance", "bedroom_pop", "heartbreak", "love_songs", "rainy_day", "chill_pop", "focus", "feel_good", "road_trip", "energetic", "workout"),
    )
}
