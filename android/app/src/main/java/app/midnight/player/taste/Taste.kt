package app.midnight.player.taste

import app.midnight.player.data.Play
import app.midnight.player.data.Track
import java.time.Instant
import java.time.ZoneId
import kotlin.math.abs
import kotlin.math.ln
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.tanh
import kotlin.random.Random

/**
 * What the listener likes, learned from plays and skips. Ported from the desktop engine's taste.py, minus the parts
 * that need the desktop's ratings and audio analysis. Plays shorter than [MIN_PLAY_SECONDS] are taps, not listens,
 * and are ignored.
 */
class Taste(
    allTracks: List<Track>,
    rawPlays: List<Play>,
    val now: Long,
    val liked: Set<String> = emptySet(),
    private val zone: ZoneId = ZoneId.systemDefault(),
) {
    companion object {
        const val MIN_PLAY_SECONDS = 2.0
        const val HALF_LIFE_DAYS = 30.0
        const val SHORT_TERM_BOOST = 0.5
        const val PLAY_CAP = 5.0
        /** A like is a 5-star rating on the desktop: (5 - 3) stars x 4, so a liked song outranks play counts. */
        const val LIKE_WEIGHT = 8.0
        const val LIKE_BONUS = 0.25
        const val STREAM_SECONDS = 30.0
        const val BROWSE_GAP = 40
        const val BROWSE_SKIP_FACTOR = 0.25
        const val EARLY_SKIP_SECONDS = 10.0
        const val FINISH_RATIO = 0.8
        const val PARTIAL_WEIGHT = 0.4
        const val SKIP_STREAK_COUNT = 3
        const val SKIP_STREAK_DAYS = 14
        const val SKIP_STREAK_FACTOR = 0.2
        const val W_TRACK = 0.6
        const val W_ARTIST = 0.25
        const val W_GENRE = 0.15
        const val EXPLORE_BONUS = 0.1
        const val EXPLORE_RATIO = 0.2
        const val ARTIST_WINDOW = 4
        const val ARTIST_CAP_RATIO = 0.2
        const val ARTIST_REPEAT_PENALTY = 0.2
        const val BPM_TRANSITION_SCALE = 40.0
        const val BPM_TRANSITION_WEIGHT = 0.25
        const val HOUR_PRIOR_WEIGHT = 2.0
        const val HOUR_NEIGHBOR_WEIGHT = 0.25
        const val HOUR_SKIP_DECAY = 0.25
        const val HOUR_MOOD_WEIGHT = 0.08
        const val COLD_START_PLAYS = 20
        const val COLD_START_PRIOR_WEIGHT = 0.45
        const val COLD_START_MIN_NOISE = 0.02
        const val DEFAULT_BPM_CENTER = 105.0
        const val DEFAULT_BPM_SPREAD = 35.0
        const val NOISE = 0.15
        const val STRICT_CAP_ARTISTS = 5

        /** Score of one play: early skips < 10 s count most negative, late skips < 30 s less, >= 80 % heard is 1. */
        fun playWeight(listened: Double, duration: Double): Double {
            if (duration <= 0) return 0.0
            if (listened < min(STREAM_SECONDS, duration)) return if (listened < min(EARLY_SKIP_SECONDS, duration)) -1.0 else -0.5
            return if (listened / duration >= FINISH_RATIO) 1.0 else PARTIAL_WEIGHT
        }

        fun recencyWeight(ageDays: Double): Double {
            val age = max(0.0, ageDays)
            var decay = 0.5.pow(age / HALF_LIFE_DAYS)
            if (age <= 1.0) decay *= 1.0 + SHORT_TERM_BOOST * (1.0 - age)
            return decay
        }

        fun artistKey(t: Track) = t.artistName.lowercase()

        /** The same song in another file (an MP3 and a FLAC copy, or one per folder): title without bracketed notes
         *  and first artist, lowercased with punctuation dropped. Null for an untitled file, which only matches itself. */
        fun songKey(t: Track): String? {
            fun norm(s: String) = s.lowercase().replace(Regex("""[^\p{L}\p{N}]+"""), " ").trim()
            // "(2021 Remaster)", "[Live]" and a " - 2021 Remaster" ending are notes, not part of the song's name
            val bare = Regex("""\s+-\s+[^-]*remaster[^-]*$""", RegexOption.IGNORE_CASE).replace(t.title, "")
            val title = norm(Regex("""\s*[(\[][^)\]]*[)\]]""").replace(bare, " ")).ifEmpty { norm(t.title) }
            if (title.isEmpty()) return null
            // first artist, as on desktop: "A & B", "A, B", "A; B" and "A feat. B" all count as A
            val artist = t.artist.split(Regex("""[;&,]|\bfeat\.?(?=\s|$)""", RegexOption.IGNORE_CASE)).first()
            return title + "|" + norm(artist)
        }

        /** Who a song counts as when spreading a list: its artist, else (untagged rips) its album without bracketed
         *  notes, so a big album with no artist tag counts as one artist, not as none. */
        fun spreadKey(t: Track): String {
            val a = artistKey(t)
            if (a.isNotEmpty()) return a
            val album = Regex("""\s*[(\[][^)\]]*[)\]]""").replace(t.album.lowercase(), "").trim(' ', '-')
            return if (album.isNotEmpty()) "album:$album" else ""
        }

        /** Gaussian prior in (0, 1] for tempos near the target; 0.5 when the tempo is unknown. */
        fun bpmPrior(bpm: Int?, target: Double): Double {
            if (bpm == null || bpm <= 0) return 0.5
            val d = (bpm - target) / DEFAULT_BPM_SPREAD
            return kotlin.math.exp(-0.5 * d * d)
        }
    }

    /** Game rips and vocal-remover stems stay in the library but out of every made list (as on the desktop). */
    val tracks: List<Track> = allTracks.filter { !Moods.isGameRip(it) && !Moods.isStem(it) }

    /** Plays that count: anything under two seconds is a mis-tap or a quick skip through and says nothing. */
    val plays: List<Play> = rawPlays.filter { it.listened >= MIN_PLAY_SECONDS }
    val byId: Map<String, Track> = tracks.associateBy { it.id }
    private val songKeys: Map<String, String?> by lazy { tracks.associate { it.id to songKey(it) } }
    private fun keyOf(t: Track): String? = if (t.id in songKeys) songKeys[t.id] else songKey(t)
    val track = HashMap<String, Double>()
    private val skipStreaked = HashSet<String>()
    val artist: Map<String, Double>
    val genre: Map<String, Double>
    val playCounts: Map<String, Int> = plays.groupingBy { it.trackId }.eachCount()
    val hourMoods: List<Map<String, Double>>

    fun hourOf(epochSeconds: Long) = Instant.ofEpochSecond(epochSeconds).atZone(zone).hour

    init {
        val evidence = HashMap<String, Double>()
        computeTrackAffinities(evidence)
        artist = groupAffinities(evidence) { listOf(artistKey(it)) }
        genre = groupAffinities(evidence) { Moods.trackGenres(it.genre) }
        hourMoods = hourlyMoodProfile()
    }

    /** Cold-start priors: how common each genre is here, and the tempo listened to (overall and by hour). */
    private val genrePriors = HashMap<String, Double>()
    private var preferredBpm: Double? = null
    private val hourBpm = arrayOfNulls<Double>(24)

    init { buildPriors() }

    private fun buildPriors() {
        val counts = HashMap<String, Int>()
        for (t in tracks) for (g in Moods.trackGenres(t.genre)) counts[g] = (counts[g] ?: 0) + 1
        val maxCount = counts.values.maxOrNull() ?: 1
        counts.forEach { (g, c) -> genrePriors[g] = ln(1.0 + c) / ln(1.0 + maxCount) }
        var sum = 0.0; var w = 0.0
        val hs = DoubleArray(24); val hw = DoubleArray(24)
        for (p in plays) {
            val bpm = byId[p.trackId]?.bpm?.takeIf { it > 0 } ?: continue
            val pw = playWeight(p.listened, p.duration)
            if (pw <= 0) continue
            val rec = recencyWeight((now - p.at) / 86400.0)
            sum += bpm * pw * rec; w += pw * rec
            val hour = hourOf(p.at)
            for ((delta, nw) in listOf(0 to 1.0, -1 to HOUR_NEIGHBOR_WEIGHT, 1 to HOUR_NEIGHBOR_WEIGHT)) {
                val h = (hour + delta + 24) % 24
                hs[h] += bpm * pw * rec * nw; hw[h] += pw * rec * nw
            }
        }
        for (t in tracks) if (t.id in liked && (t.bpm ?: 0) > 0) { sum += t.bpm!! * 2.0; w += 2.0 }
        preferredBpm = if (w > 0) sum / w else null
        for (h in 0 until 24) hourBpm[h] = if (hw[h] > 0) hs[h] / hw[h] else null
    }

    private fun coldStartPrior(t: Track, hour: Int?): Double {
        val genrePrior = Moods.trackGenres(t.genre).maxOfOrNull { g -> max(genre[g] ?: 0.0, 0.5 * (genrePriors[g] ?: 0.0)) } ?: 0.0
        var target = (if (hour != null) hourBpm[((hour % 24) + 24) % 24] else null) ?: preferredBpm
        if (target == null && hour != null) {
            val r = Moods.ALL.getValue(moodsForHour(hour).first()).bpm
            target = (r.first + r.last) / 2.0
        }
        return 0.5 * genrePrior + 0.5 * bpmPrior(t.bpm, target ?: DEFAULT_BPM_CENTER)
    }

    private fun browsingSkips(): Set<Int> {
        val order = plays.indices.sortedBy { plays[it].at }
        val out = HashSet<Int>()
        for (i in 0 until order.size - 1) {
            val a = order[i]; val b = order[i + 1]
            if (plays[a].listened < STREAM_SECONDS && plays[b].listened < STREAM_SECONDS && plays[b].at - plays[a].at <= BROWSE_GAP) {
                out += a; out += b
            }
        }
        return out
    }

    private fun skipStreakActive(trackPlays: List<Play>): Boolean {
        val relevant = trackPlays.filter { it.at <= now }.sortedBy { it.at }
        if (relevant.size < SKIP_STREAK_COUNT) return false
        val recent = relevant.takeLast(SKIP_STREAK_COUNT)
        if (!recent.all { playWeight(it.listened, it.duration) < 0 }) return false
        return (now - recent.last().at) / 86400.0 <= SKIP_STREAK_DAYS
    }

    private fun computeTrackAffinities(evidence: MutableMap<String, Double>) {
        val sums = HashMap<String, Double>()
        val byTrack = HashMap<String, MutableList<Play>>()
        val browsing = browsingSkips()
        plays.forEachIndexed { i, p ->
            val w = playWeight(p.listened, p.duration) * recencyWeight((now - p.at) / 86400.0)
            sums[p.trackId] = (sums[p.trackId] ?: 0.0) + w * if (i in browsing && w < 0) BROWSE_SKIP_FACTOR else 1.0
            byTrack.getOrPut(p.trackId) { mutableListOf() } += p
        }
        for (t in tracks) {
            val total = sums[t.id]
            val isLiked = t.id in liked
            if (total == null && !isLiked) continue
            val raw = (total ?: 0.0).coerceIn(-PLAY_CAP, PLAY_CAP) + if (isLiked) LIKE_WEIGHT else 0.0
            var aff = tanh(raw / 2)
            val streaked = skipStreakActive(byTrack[t.id].orEmpty())
            if (aff > 0 && streaked) aff *= SKIP_STREAK_FACTOR
            track[t.id] = aff
            evidence[t.id] = max(1.0, abs(raw))
            if (streaked) skipStreaked += t.id
        }
    }

    private fun groupAffinities(weights: Map<String, Double>, keys: (Track) -> List<String>): Map<String, Double> {
        val sums = HashMap<String, Double>()
        val totals = HashMap<String, Double>()
        for (t in tracks) {
            val aff = track[t.id] ?: continue
            val w = weights[t.id] ?: 1.0
            for (k in keys(t)) {
                if (k.isEmpty()) continue
                sums[k] = (sums[k] ?: 0.0) + aff * w
                totals[k] = (totals[k] ?: 0.0) + w
            }
        }
        return sums.mapValues { (k, v) -> v / totals.getValue(k) }
    }

    private fun hourlyMoodProfile(): List<Map<String, Double>> {
        val pos = List(24) { HashMap<String, Double>() }
        val neg = List(24) { HashMap<String, Double>() }
        for (p in plays) {
            val t = byId[p.trackId] ?: continue
            val w = playWeight(p.listened, p.duration)
            if (w == 0.0) continue
            val rec = recencyWeight((now - p.at) / 86400.0)
            val moods = Moods.ALL.keys.filter { Moods.inMood(t, it) }
            val hour = hourOf(p.at)
            for ((delta, nw) in listOf(0 to 1.0, -1 to HOUR_NEIGHBOR_WEIGHT, 1 to HOUR_NEIGHBOR_WEIGHT)) {
                val h = (hour + delta + 24) % 24
                for (m in moods) {
                    val target = if (w > 0) pos[h] else neg[h]
                    target[m] = (target[m] ?: 0.0) + abs(w) * rec * nw
                }
            }
        }
        return List(24) { h ->
            val raw = HashMap<String, Double>()
            Moods.ALL.keys.forEach { raw[it] = 0.0 }
            val extras = Moods.TIME_MOOD_EXTRAS.getValue(Moods.daypart(h))
            extras.forEachIndexed { i, m -> raw[m] = HOUR_PRIOR_WEIGHT * 0.45 * (extras.size - 1 - i) / max(1, extras.size - 1) }
            val (d1, d2) = Moods.defaultTimeMoods(h)
            raw[d1] = HOUR_PRIOR_WEIGHT
            raw[d2] = HOUR_PRIOR_WEIGHT * 0.6
            for (m in Moods.ALL.keys) raw[m] = max(0.0, raw.getValue(m) + (pos[h][m] ?: 0.0) - HOUR_SKIP_DECAY * (neg[h][m] ?: 0.0))
            val peak = raw.values.maxOrNull()?.takeIf { it > 0 } ?: 1.0
            raw.mapValues { it.value / peak }
        }
    }

    fun moodsForHour(hour: Int): List<String> {
        val profile = hourMoods[((hour % 24) + 24) % 24]
        val (d1, d2) = Moods.defaultTimeMoods(hour)
        val defaults = mapOf(d1 to 0, d2 to 1)
        return Moods.ALL.keys.sortedWith(compareBy({ -profile.getValue(it) }, { defaults[it] ?: Moods.ALL.size }))
    }

    fun artistAffinity(t: Track) = artist[artistKey(t)] ?: 0.0

    fun genreAffinity(t: Track): Double {
        val g = Moods.trackGenres(t.genre)
        return if (g.isEmpty()) 0.0 else g.sumOf { genre[it] ?: 0.0 } / g.size
    }

    fun isTrackDisliked(t: Track) = (track[t.id] ?: 0.0) < 0.0
    fun isGroupDisliked(t: Track) = artistAffinity(t) < 0.0 || Moods.trackGenres(t.genre).any { (genre[it] ?: 0.0) < 0.0 }

    fun isExploreCandidate(t: Track, maxPlays: Int = 1): Boolean {
        if ((playCounts[t.id] ?: 0) > maxPlays || isTrackDisliked(t) || isGroupDisliked(t)) return false
        return artistAffinity(t) > 0.0 || Moods.trackGenres(t.genre).any { (genre[it] ?: 0.0) > 0.0 }
    }

    fun isDiscoverable(t: Track) = t.id !in track && isExploreCandidate(t, 0)

    fun coldStartBlend() = max(0.0, 1.0 - plays.size.toDouble() / COLD_START_PLAYS)

    fun score(t: Track, hour: Int? = null): Double {
        val tAff = track[t.id] ?: 0.0
        var total = W_TRACK * tAff + W_ARTIST * artistAffinity(t) + W_GENRE * genreAffinity(t)
        if (t.id !in track) total += EXPLORE_BONUS
        if (t.id in liked && tAff > 0 && t.id !in skipStreaked) total += LIKE_BONUS
        if (hour != null && !isTrackDisliked(t)) {
            val profile = hourMoods[((hour % 24) + 24) % 24]
            total += HOUR_MOOD_WEIGHT * (Moods.ALL.keys.filter { Moods.inMood(t, it) }.maxOfOrNull { profile.getValue(it) } ?: 0.0)
        }
        // Few plays yet: lean on the library's genres and the tempo listened to, so first mixes already fit
        val blend = coldStartBlend()
        if (blend > 0 && !isTrackDisliked(t) && !isGroupDisliked(t)) total += blend * COLD_START_PRIOR_WEIGHT * coldStartPrior(t, hour)
        return total
    }

    private fun gauss(rng: Random, sigma: Double): Double {
        val u1 = rng.nextDouble().coerceAtLeast(1e-12)
        val u2 = rng.nextDouble()
        return sigma * kotlin.math.sqrt(-2.0 * ln(u1)) * kotlin.math.cos(2 * Math.PI * u2)
    }

    /** A mood mix: songs in the mood, with the artist cap kept strictly once enough artists fit the mood. */
    fun generate(mood: String, size: Int, rng: Random, hour: Int? = null): List<String> {
        val pool = tracks.filter { Moods.inMood(it, mood) }
        val keys = pool.groupingBy { spreadKey(it) }.eachCount()
        val top = keys.values.maxOrNull() ?: 0
        val strict = keys.size >= STRICT_CAP_ARTISTS || (pool.size > size && top > pool.size / 2)
        return pick(pool, size, rng, hour, strictCap = strict)
    }

    /**
     * Up to [size] of the candidates, best first, spread across artists: no artist over 20 % of the list or twice
     * within four songs, gentle tempo steps, and a fifth of the slots kept for songs not played yet.
     * [strictCap] never lets one artist go over the cap, even if the list comes out shorter.
     */
    fun pick(
        candidates: List<Track>, size: Int, rng: Random, hour: Int? = null,
        reserveExplore: Boolean = true, strictCap: Boolean = false, noise: Double? = null,
    ): List<String> {
        val target = min(size, candidates.size)
        if (target <= 0) return emptyList()
        val sigma = noise ?: NOISE * max(COLD_START_MIN_NOISE / NOISE, 1.0 - coldStartBlend())
        val scores = candidates.associate { it.id to score(it, hour) + gauss(rng, sigma) }
        val exploreCands = if (reserveExplore) candidates.filter { isExploreCandidate(it) } else emptyList()
        val exploreIds = exploreCands.map { it.id }.toSet()
        val exploreTarget = if (exploreCands.isNotEmpty()) Math.round(target * EXPLORE_RATIO).toInt() else 0
        val exploreSlots = HashSet<Int>()
        if (exploreTarget > 0) {
            val step = max(2, target / exploreTarget)
            var pos = step - 1
            while (exploreSlots.size < exploreTarget && pos < target) { exploreSlots += pos; pos += step }
            // Short lists: fill the remaining explore slots from the end
            for (p in target - 1 downTo 1) { if (exploreSlots.size >= exploreTarget) break; exploreSlots += p }
        }
        val core = candidates.filter { !isTrackDisliked(it) && !isGroupDisliked(it) }
        val neutral = candidates.filter { !isTrackDisliked(it) }
        val disliked = candidates.filter { isTrackDisliked(it) }
        val cap = max(if (strictCap) 2 else 1, (target * ARTIST_CAP_RATIO).toInt())

        val picked = mutableListOf<String>()
        val used = HashSet<String>()   // ids, plus the song keys of picked songs so a second copy never joins
        val recent = mutableListOf<String>()
        val counts = HashMap<String, Int>()
        var lastBpm: Int? = null
        var explored = 0
        for (step in 0 until target) {
            val wantExplore = step in exploreSlots && explored < exploreTarget
            val pools = if (wantExplore) listOf(exploreCands, core, neutral, disliked) else listOf(core, neutral, disliked)
            var chosen: Track? = null
            loop@ for (overflow in if (strictCap) listOf(false) else listOf(false, true)) {
                for (pool in pools) {
                    chosen = selectDiverse(pool, used, recent, counts, cap, lastBpm, scores, overflow)
                    if (chosen != null) break@loop
                }
            }
            val c = chosen ?: break
            picked += c.id
            used += c.id
            keyOf(c)?.let { used += it }
            val a = spreadKey(c)
            recent += a
            if (a.isNotEmpty()) counts[a] = (counts[a] ?: 0) + 1
            c.bpm?.let { lastBpm = it }
            if (c.id in exploreIds) explored++
        }
        return picked
    }

    private fun selectDiverse(
        candidates: List<Track>, used: Set<String>, recent: List<String>, counts: Map<String, Int>, cap: Int,
        lastBpm: Int?, scores: Map<String, Double>, allowOverflow: Boolean,
    ): Track? {
        val unused = candidates.filter { it.id !in used && keyOf(it)?.let { k -> k !in used } != false }
        if (unused.isEmpty()) return null
        val remaining = unused.filter { spreadKey(it).isNotEmpty() }.groupingBy { spreadKey(it) }.eachCount()
        for (enforceCap in if (allowOverflow) listOf(true, false) else listOf(true)) {
            for (gap in listOf(ARTIST_WINDOW, ARTIST_WINDOW - 1, 2, 1, 0)) {
                val window = if (gap > 0) recent.takeLast(gap).toSet() else emptySet()
                val eligible = unused.filter {
                    val a = spreadKey(it)
                    a.isEmpty() || (!(enforceCap && (counts[a] ?: 0) >= cap) && a !in window)
                }
                if (eligible.isNotEmpty()) {
                    return eligible.maxBy {
                        val a = spreadKey(it)
                        val share = if (a.isEmpty()) 0.0 else {
                            val budget = min(cap, (counts[a] ?: 0) + (remaining[a] ?: 0))
                            (counts[a] ?: 0).toDouble() / max(1, budget)
                        }
                        val bpmPenalty = if (lastBpm != null && it.bpm != null) abs(it.bpm - lastBpm) / BPM_TRANSITION_SCALE * BPM_TRANSITION_WEIGHT else 0.0
                        scores.getValue(it.id) - bpmPenalty - ARTIST_REPEAT_PENALTY * share
                    }
                }
            }
        }
        return null
    }
}
