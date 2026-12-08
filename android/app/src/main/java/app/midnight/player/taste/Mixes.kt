package app.midnight.player.taste

import app.midnight.player.data.Mix
import app.midnight.player.data.Play
import app.midnight.player.data.Track
import kotlin.random.Random

/** The made-for-you lists, ported from the desktop engine's autolists.py. The same seed always gives the same lists;
 *  the app picks a new seed each time it opens, so a reload brings new mixes. */
object Mixes {
    const val SIZE = 30
    const val MIN_TRACKS = 5
    const val DAILY_MIXES = 3
    const val DAILY_MIN_TRACKS = 15
    const val BIG_LIBRARY = 200
    const val MIX_MIN_ARTISTS = 4
    const val SESSION_GAP = 30 * 60
    /** A Daily Mix sharing more than this share of its songs with earlier Daily Mixes is a near-duplicate, dropped. */
    const val MIX_MAX_OVERLAP = 0.5
    const val CIRCLE_SIZE = 12
    /** Random wobble on each song's score in a Daily Mix: enough that songs scoring about the same trade places each
     *  time the app opens (the usual 0.15 only reorders the same songs), while favourites still come up most. */
    const val DAILY_NOISE = 0.45
    /** Each open, a genre's or artist's weight is scaled by a random 0.5-1.5, so the Daily Mixes are built around a
     *  different lineup each time (always the same top genre made every open look like the same mixes). */
    const val ROTATE = 0.5
    /** Share of a Daily Mix kept for songs new to you (played at most once), the rest is songs you play. */
    const val NEW_SHARE = 0.4

    fun dailyMinimum(taste: Taste) = if (taste.tracks.size >= BIG_LIBRARY) DAILY_MIN_TRACKS else MIN_TRACKS

    private fun key(t: Track) = t.artistName.lowercase()

    fun onRepeat(plays: List<Play>, now: Long, size: Int, byId: Map<String, Track>): List<String> {
        val totals = HashMap<String, Double>()
        for (p in plays) {
            if (p.listened < Taste.MIN_PLAY_SECONDS || (now - p.at) / 86400.0 > 30) continue
            totals[p.trackId] = (totals[p.trackId] ?: 0.0) + maxOf(0.0, Taste.playWeight(p.listened, p.duration))
        }
        val seen = HashSet<String>()   // one copy per song: the most played copy stays
        return totals.entries.filter { it.value > 0 }.sortedByDescending { it.value }
            .filter { e -> byId[e.key]?.let { Taste.songKey(it) }?.let { seen.add(it) } != false }
            .take(size).map { it.key }
    }

    /** {artist: {other artist: weight}} for artists played in the same listening session. */
    fun playedTogether(plays: List<Play>, byId: Map<String, Track>): Map<String, Map<String, Double>> {
        val together = HashMap<String, HashMap<String, Double>>()
        var session = HashSet<String>()
        var last: Long? = null
        fun flush() {
            for (a in session) for (b in session) if (a != b) {
                val m = together.getOrPut(a) { HashMap() }
                m[b] = (m[b] ?: 0.0) + 1.0 / maxOf(1, session.size - 1)
            }
            session = HashSet()
        }
        for (p in plays.sortedBy { it.at }) {
            if (last != null && p.at - last > SESSION_GAP) flush()
            byId[p.trackId]?.let { if (it.artistName.isNotEmpty()) session += key(it) }
            last = p.at
        }
        flush()
        return together
    }

    fun listeningTime(plays: List<Play>, byId: Map<String, Track>, now: Long, days: Int = 90): Map<String, Double> {
        val totals = HashMap<String, Double>()
        for (p in plays) {
            val t = byId[p.trackId] ?: continue
            if (t.artistName.isEmpty() || now - p.at > days * 86400L) continue
            totals[key(t)] = (totals[key(t)] ?: 0.0) + maxOf(0.0, Taste.playWeight(p.listened, p.duration))
        }
        return totals
    }

    private fun overlapsTooMuch(tracks: List<String>, used: Set<String>) = tracks.count { it in used } > tracks.size * MIX_MAX_OVERLAP

    private fun subtitleFor(tracks: List<String>, byId: Map<String, Track>, lead: String? = null): String {
        val counts = tracks.mapNotNull { byId[it]?.artistName?.takeIf { a -> a.isNotEmpty() } }.groupingBy { it }.eachCount()
        val names = counts.entries.sortedByDescending { it.value }.map { it.key }.filter { !it.equals(lead, true) }
        val shown = (listOfNotNull(lead) + names).take(3)
        return if (shown.isEmpty()) "" else shown.joinToString(", ") + " and more"
    }

    /** A genre's place among the Daily Mixes: how much it is liked, plus how well its songs fit this hour's moods. */
    private fun genreHourScore(g: String, songs: List<Track>, taste: Taste, hour: Int): Double {
        val profile = taste.hourMoods[((hour % 24) + 24) % 24]
        val hits = songs.map { t -> Moods.ALL.keys.filter { Moods.inMood(t, it) }.maxOfOrNull { profile.getValue(it) } ?: 0.0 }
        return (taste.genre[g] ?: 0.0) + Taste.HOUR_MOOD_WEIGHT * (if (hits.isEmpty()) 0.0 else hits.average())
    }

    /**
     * A Daily Mix as in Spotify: songs you play a lot plus songs new to you. About [NEW_SHARE] of it is songs played at
     * most once that fit the mix (same genre or artists, from the pool or the rest of the library), one every few songs.
     */
    private fun dailyPick(taste: Taste, pool: List<Track>, rng: Random, hour: Int): List<String> {
        val poolIds = pool.map { it.id }
        val fresh = (pool + SmartShuffle.candidates(taste, poolIds)).distinctBy { it.id }.filter { taste.isExploreCandidate(it) }
        val new = taste.pick(fresh, (SIZE * NEW_SHARE).toInt(), rng, hour, reserveExplore = false, noise = DAILY_NOISE)
        val newSongs = new.mapNotNull { taste.byId[it]?.let { t -> Taste.songKey(t) } }.toSet()
        val rest = pool.filter { it.id !in new && Taste.songKey(it) !in newSongs }
        val known = taste.pick(rest, SIZE - new.size, rng, hour, strictCap = true, noise = DAILY_NOISE).toMutableList()
        // one new song after every two known ones; what is left of either goes at the end
        val out = mutableListOf<String>()
        val n = new.iterator()
        known.forEachIndexed { i, id -> out += id; if (i % 2 == 1 && n.hasNext()) out += n.next() }
        n.forEachRemaining { out += it }
        return out
    }

    /** Daily Mixes around the artists listened to most, each capped per artist and never a near-copy of an earlier mix. */
    private fun artistMixes(taste: Taste, rng: Random, hour: Int, count: Int, taken: Set<String>, usedIn: Set<String>): List<Pair<List<String>, String>> {
        val byId = taste.byId
        val byArtist = taste.tracks.filter { it.artistName.isNotEmpty() }.groupBy { key(it) }
        val names = taste.tracks.filter { it.artistName.isNotEmpty() }.associate { key(it) to it.artistName }
        val together = playedTogether(taste.plays, byId)
        val disliked = taste.artist.filterValues { it < 0 }.keys
        val out = mutableListOf<Pair<List<String>, String>>()
        val featured = HashMap<String, Int>()
        var used = usedIn
        // Most played artists lead most often, but the lineup rotates each time the app opens (see [ROTATE])
        val seeds = listeningTime(taste.plays, byId, taste.now).entries.sortedBy { it.key }
            .map { it.key to it.value * (1 - ROTATE + 2 * ROTATE * rng.nextDouble()) }.sortedByDescending { it.second }
        for ((seed, _) in seeds) {
            if (out.size >= count) break
            val own = byArtist[seed].orEmpty()
            if (own.size < 3 || seed in disliked || seed in taken || (featured[seed] ?: 0) >= 3) continue
            val circle = together[seed].orEmpty().entries.sortedByDescending { it.value }.take(CIRCLE_SIZE)
                .map { it.key }.filter { it in byArtist && it !in disliked }
            val pool = (own + circle.flatMap { byArtist.getValue(it) }).toMutableList()
            val artists = pool.map { key(it) }.toSet()
            if (artists.size < MIX_MIN_ARTISTS + 2) {
                val moods = own.flatMap { t -> Moods.ALL.keys.filter { Moods.inMood(t, it) } }.groupingBy { it }.eachCount()
                val liked = moods.entries.sortedByDescending { it.value }.take(2).map { it.key }
                pool += taste.tracks.filter { t -> key(t) !in artists && key(t) !in disliked && liked.any { Moods.inMood(t, it) } }
            }
            val tracks = dailyPick(taste, pool, rng, hour)
            val counts = tracks.groupingBy { key(byId.getValue(it)) }.eachCount()
            if (tracks.size < dailyMinimum(taste) || counts.size < MIX_MIN_ARTISTS) continue
            if (overlapsTooMuch(tracks, used)) continue
            used = used + tracks
            counts.forEach { (a, n) -> featured[a] = (featured[a] ?: 0) + n }
            out += tracks to subtitleFor(tracks, byId, names[seed])
        }
        return out
    }

    /** Mood mixes in the order they fit this hour, Daily Mixes, On Repeat and Discover. */
    fun build(taste: Taste, seed: Long, hour: Int): List<Mix> {
        val rng = Random(seed)
        val byId = taste.byId
        val lists = mutableListOf<Mix>()

        for (mood in taste.moodsForHour(hour)) {
            val tracks = taste.generate(mood, SIZE, rng, hour)
            if (tracks.size >= MIN_TRACKS) {
                lists += Mix("mood:$mood", Moods.label(mood) + " Mix", "mood", subtitleFor(tracks, byId), tracks, mood)
            }
        }

        val byGenre = HashMap<String, MutableList<Track>>()
        for (t in taste.tracks) for (g in Moods.trackGenres(t.genre)) byGenre.getOrPut(g) { mutableListOf() } += t
        // Before there is any listening history every genre counts as liked, so a new library still gets Daily Mixes
        val noHistory = taste.track.isEmpty()
        val liked = byGenre.keys.filter { g ->
            ((taste.genre[g] ?: 0.0) > 0 || (noHistory && taste.genre[g] == null)) && byGenre.getValue(g).size >= MIN_TRACKS &&
                byGenre.getValue(g).map { it.artistName }.toSet().size >= MIX_MIN_ARTISTS
        }.sorted().let { gs ->
            val w = gs.associateWith { genreHourScore(it, byGenre.getValue(it), taste, hour) * (1 - ROTATE + 2 * ROTATE * rng.nextDouble()) }
            gs.sortedWith(compareBy({ -w.getValue(it) }, { -byGenre.getValue(it).size }, { it }))
        }

        var mixes = 0
        val taken = HashSet<String>()
        val used = HashSet<String>()
        for (g in liked) {
            if (mixes == DAILY_MIXES) break
            val tracks = dailyPick(taste, byGenre.getValue(g), rng, hour)
            if (tracks.size < dailyMinimum(taste) || overlapsTooMuch(tracks, used)) continue
            mixes++
            used += tracks
            lists += Mix("daily:$mixes", "Daily Mix $mixes", "daily", subtitleFor(tracks, byId), tracks)
            tracks.groupingBy { key(byId.getValue(it)) }.eachCount().maxByOrNull { it.value }?.let { taken += it.key }
        }
        for ((tracks, subtitle) in artistMixes(taste, rng, hour, DAILY_MIXES - mixes, taken, used)) {
            mixes++
            lists += Mix("daily:$mixes", "Daily Mix $mixes", "daily", subtitle, tracks)
        }

        lists += Mix("repeat", "On Repeat", "repeat", "Songs you can't stop playing", onRepeat(taste.plays, taste.now, SIZE, byId))
        val discover = taste.tracks.filter { taste.isDiscoverable(it) }
        lists += Mix("discover", "Discover", "discover", "Songs from your library you haven't heard yet",
            taste.pick(discover, SIZE, rng, hour, reserveExplore = false))
        return lists.filter { it.trackIds.size >= MIN_TRACKS }
    }
}
