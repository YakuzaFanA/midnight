package app.midnight.player.net

import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/**
 * The only network calls the app makes. Each sends nothing but an artist, album or song title (and the song length
 * for LRCLIB matching) to iTunes Search, MusicBrainz / Cover Art Archive or LRCLIB.
 */
object Online {
    const val USER_AGENT = "MidnightDJ/0.1 (local music player)"
    private const val MAX_IMAGE = 8 * 1024 * 1024
    private const val MAX_JSON = 2 * 1024 * 1024
    private val ALLOWED_HOSTS = setOf(
        "itunes.apple.com", "musicbrainz.org", "coverartarchive.org", "lrclib.net",
    )
    private var lastMusicBrainz = 0L

    /** Set by Library from the Online lookups settings. When off, no request of that kind leaves the phone. */
    @Volatile var coversAllowed = false
    @Volatile var lyricsAllowed = false

    private fun enc(s: String) = URLEncoder.encode(s, "UTF-8")

    /** Image hosts are where the services above redirect to (Apple's CDN, archive.org); https only. */
    private fun allowedImageHost(host: String) =
        host.endsWith(".mzstatic.com") || host == "coverartarchive.org" || host.endsWith(".archive.org") || host == "archive.org"

    private fun fetch(url: String, limit: Int, image: Boolean = false): ByteArray? {
        var target = URL(url)
        repeat(5) {
            if (target.protocol != "https") return null
            val host = target.host.lowercase()
            if (!(host in ALLOWED_HOSTS || (image && allowedImageHost(host)))) return null
            val c = target.openConnection() as HttpURLConnection
            try {
                c.instanceFollowRedirects = false
                c.connectTimeout = 8000
                c.readTimeout = 10000
                c.setRequestProperty("User-Agent", USER_AGENT)
                c.setRequestProperty("Accept", if (image) "image/*" else "application/json")
                val code = c.responseCode
                if (code in 300..399) {
                    val loc = c.getHeaderField("Location") ?: return null
                    target = URL(target, loc)
                    return@repeat
                }
                if (code != 200) return null
                c.inputStream.use { input ->
                    val out = ByteArrayOutputStream()
                    val buf = ByteArray(16384)
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        out.write(buf, 0, n)
                        if (out.size() > limit) return null
                    }
                    return out.toByteArray()
                }
            } catch (e: Exception) {
                return null
            } finally {
                c.disconnect()
            }
        }
        return null
    }

    private fun json(url: String): Any? = fetch(url, MAX_JSON)?.let {
        val s = String(it, Charsets.UTF_8).trim()
        try { if (s.startsWith("[")) JSONArray(s) else JSONObject(s) } catch (e: Exception) { null }
    }

    private fun norm(s: String) = s.lowercase().replace(Regex("""[(\[].*?[)\]]"""), "").replace(Regex("[^a-z0-9]+"), " ").trim()

    /** Cover art by artist and album (or song title when there is no album): iTunes first, then MusicBrainz + CAA. */
    fun findCover(artist: String, album: String, title: String): ByteArray? {
        if (!coversAllowed || artist.isBlank() || (album.isBlank() && title.isBlank())) return null
        itunesCover(artist, album, title)?.let { return it }
        if (album.isNotBlank()) musicBrainzCover(artist, album)?.let { return it }
        return null
    }

    private fun itunesCover(artist: String, album: String, title: String): ByteArray? {
        val byAlbum = album.isNotBlank()
        val term = enc("$artist ${if (byAlbum) album else title}")
        val url = "https://itunes.apple.com/search?term=$term&media=music&entity=${if (byAlbum) "album" else "song"}&limit=8"
        val results = (json(url) as? JSONObject)?.optJSONArray("results") ?: return null
        val wantArtist = norm(artist)
        val want = norm(if (byAlbum) album else title)
        for (i in 0 until results.length()) {
            val r = results.optJSONObject(i) ?: continue
            val a = norm(r.optString("artistName"))
            val name = norm(r.optString(if (byAlbum) "collectionName" else "trackName"))
            if (a.isEmpty() || !(a.contains(wantArtist) || wantArtist.contains(a))) continue
            if (!(name.contains(want) || want.contains(name))) continue
            val art = r.optString("artworkUrl100").takeIf { it.startsWith("https://") } ?: continue
            return fetch(art.replace("100x100bb", "600x600bb"), MAX_IMAGE, image = true)
        }
        return null
    }

    private fun musicBrainzCover(artist: String, album: String): ByteArray? {
        // MusicBrainz asks for at most one request a second
        synchronized(this) {
            val wait = 1100 - (System.currentTimeMillis() - lastMusicBrainz)
            if (wait > 0) Thread.sleep(wait)
            lastMusicBrainz = System.currentTimeMillis()
        }
        val q = enc("release:\"${album.replace("\"", "")}\" AND artist:\"${artist.replace("\"", "")}\"")
        val releases = (json("https://musicbrainz.org/ws/2/release/?query=$q&fmt=json&limit=5") as? JSONObject)
            ?.optJSONArray("releases") ?: return null
        for (i in 0 until minOf(releases.length(), 3)) {
            val id = releases.optJSONObject(i)?.optString("id")?.takeIf { it.matches(Regex("[0-9a-f-]{36}")) } ?: continue
            fetch("https://coverartarchive.org/release/$id/front-500", MAX_IMAGE, image = true)?.let { return it }
        }
        return null
    }

    data class FoundLyrics(val synced: String?, val plain: String?, val instrumental: Boolean)

    internal data class Candidate(
        val durationSec: Double,
        val album: String,
        val synced: String?,
        val plain: String? = null,
        val instrumental: Boolean = false,
    )

    private fun JSONObject.str(key: String) = optString(key).takeIf { it.isNotBlank() && it != "null" }

    /** Lyrics from LRCLIB by artist, title, album and length; synced .lrc when it has them. */
    fun findLyrics(artist: String, title: String, album: String, durationSec: Long): FoundLyrics? {
        if (!lyricsAllowed || artist.isBlank() || title.isBlank()) return null
        val base = "https://lrclib.net/api/get?artist_name=${enc(artist)}&track_name=${enc(title)}" +
            (if (album.isNotBlank()) "&album_name=${enc(album)}" else "") +
            (if (durationSec > 0) "&duration=$durationSec" else "")
        val exact = (json(base) as? JSONObject)?.let { exactLyrics(it, durationSec) }
        if (exact != null && (exact.synced != null || exact.instrumental)) return exact
        if (durationSec <= 0L) return exact
        // The exact match may be plain text only; another upload of the same song often has it synced
        val search = json("https://lrclib.net/api/search?artist_name=${enc(artist)}&track_name=${enc(title)}") as? JSONArray
            ?: return exact
        val chosen = chooseSynced(searchCandidates(search), durationSec, album) ?: return exact
        return FoundLyrics(chosen.synced, chosen.plain, chosen.instrumental)
    }

    internal fun exactLyrics(o: JSONObject, durationSec: Long): FoundLyrics? {
        val d = o.optDouble("duration", 0.0)
        val tooFar = durationSec > 0L && d > 0.0 && kotlin.math.abs(d - durationSec) > 2.0
        val synced = if (tooFar) null else o.str("syncedLyrics")
        val plain = o.str("plainLyrics")
        val instrumental = o.optBoolean("instrumental", false)
        if (synced == null && plain == null && !instrumental) return null
        return FoundLyrics(synced, plain, instrumental)
    }

    internal fun searchCandidates(results: JSONArray): List<Candidate> = buildList {
        for (i in 0 until results.length()) {
            val o = results.optJSONObject(i) ?: continue
            add(
                Candidate(
                    durationSec = o.optDouble("duration", 0.0),
                    album = o.str("albumName") ?: "",
                    synced = o.str("syncedLyrics"),
                    plain = o.str("plainLyrics"),
                    instrumental = o.optBoolean("instrumental", false),
                ),
            )
        }
    }

    internal fun chooseSynced(results: List<Candidate>, durationSec: Long, album: String): Candidate? {
        if (durationSec <= 0L) return null
        val wantAlbum = norm(album)
        return results
            .filter { !it.synced.isNullOrBlank() && it.durationSec > 0.0 && kotlin.math.abs(it.durationSec - durationSec) <= 2.0 }
            .minWithOrNull(
                compareBy<Candidate>(
                    { Math.round(kotlin.math.abs(it.durationSec - durationSec) * 1_000_000.0) },
                    { if (wantAlbum.isNotEmpty() && norm(it.album) == wantAlbum) 0 else 1 },
                ),
            )
    }
}
