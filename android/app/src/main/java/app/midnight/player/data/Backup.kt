package app.midnight.player.data

import android.util.Base64
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.abs

/** A backup that cannot be read; the message is shown to the person as is. */
class BackupException(message: String) : Exception(message)

/** What identifies a song across phones, since its id (the file's content URI) changes. */
data class Fingerprint(val title: String, val artist: String, val album: String, val durationMs: Long, val size: Long)

class PlaylistBackup(val id: String, val name: String, val trackIds: List<String>, val coverBase64: String?)

class BackupData(
    val liked: List<String>,
    val playlists: List<PlaylistBackup>,
    val plays: List<Play>,
    val recent: List<String>,
    val lyricOffsets: Map<String, Long>,
    val settings: Settings,
    val songs: Map<String, Fingerprint>,
)

class MergeResult(
    val liked: List<String>,
    val playlists: List<Playlist>,
    val plays: List<Play>,
    val recent: List<String>,
    val lyricOffsets: Map<String, Long>,
    val settings: Settings,
    val restoredLikes: Int,
    val restoredPlaylists: Int,
    val restoredPlays: Int,
    /** Songs named in the backup that this phone does not have. */
    val skippedSongs: Int,
)

/** Saving and restoring likes, playlists, plays and settings as one JSON file. */
object Backup {
    const val VERSION = 1
    private const val MAX_PLAYS = 5000
    private const val MAX_RECENT = 12
    private const val DURATION_SLOP_MS = 1500L
    private const val TRACK_PREFIX = "track:"

    private fun recentTrackId(key: String) = if (key.startsWith(TRACK_PREFIX)) key.substring(TRACK_PREFIX.length) else null

    fun fileName(date: java.time.LocalDate) = "midnight-backup-$date.json"

    private fun referencedIds(
        liked: List<String>, playlistTracks: List<List<String>>, plays: List<Play>, recent: List<String>, offsets: Set<String>,
    ): Set<String> {
        val ids = LinkedHashSet<String>()
        ids += liked
        playlistTracks.forEach { ids += it }
        plays.forEach { ids += it.trackId }
        recent.forEach { k -> recentTrackId(k)?.let { ids += it } }
        ids += offsets
        return ids
    }

    fun build(
        tracks: List<Track>, liked: List<String>, playlists: List<Playlist>, plays: List<Play>, recent: List<String>,
        lyricOffsets: Map<String, Long>, settings: Settings, readCover: (String) -> ByteArray?,
        encode: (ByteArray) -> String = { Base64.encodeToString(it, Base64.NO_WRAP) },
    ): String {
        val byId = tracks.associateBy { it.id }
        val songs = JSONObject()
        for (id in referencedIds(liked, playlists.map { it.trackIds }, plays, recent, lyricOffsets.keys)) byId[id]?.let { t ->
            songs.put(id, JSONObject().put("title", t.title).put("artist", t.artist).put("album", t.album).put("durationMs", t.durationMs).put("size", t.size))
        }
        val pls = JSONArray()
        for (p in playlists) {
            val o = JSONObject().put("id", p.id).put("name", p.name).put("tracks", JSONArray(p.trackIds))
            p.cover?.let { c -> readCover(c)?.let { o.put("cover", encode(it)) } }
            pls.put(o)
        }
        return JSONObject()
            .put("version", VERSION)
            .put("liked", JSONArray(liked))
            .put("playlists", pls)
            .put("plays", JSONArray(plays.map { JSONArray(listOf(it.trackId, it.at, it.listened, it.duration)) }))
            .put("recent", JSONArray(recent))
            .put("lyricOffsets", JSONObject(lyricOffsets))
            .put("settings", settingsToJson(settings))
            .put("songs", songs)
            .toString()
    }

    fun parse(json: String): BackupData {
        val root = try { JSONObject(json) } catch (e: Exception) { throw BackupException("This file is not a Midnight backup.") }
        val version = root.opt("version")
        if (version !is Number) throw BackupException("This file is not a Midnight backup.")
        if (version.toInt() != VERSION) throw BackupException("This backup is from a different version of Midnight (version ${version.toInt()}). Update the app and try again.")
        try {
            val songs = HashMap<String, Fingerprint>()
            root.optJSONObject("songs")?.let { o ->
                for (k in o.keys()) o.optJSONObject(k)?.let {
                    songs[k] = Fingerprint(it.optString("title"), it.optString("artist"), it.optString("album"), it.optLong("durationMs"), it.optLong("size"))
                }
            }
            val playlists = root.optJSONArray("playlists")?.let { a ->
                (0 until a.length()).mapNotNull { i ->
                    a.optJSONObject(i)?.let { o ->
                        PlaylistBackup(o.getString("id"), o.getString("name"), o.optJSONArray("tracks").strs(), o.optString("cover").takeIf { it.isNotEmpty() })
                    }
                }
            }.orEmpty()
            val plays = root.optJSONArray("plays")?.let { a ->
                (0 until a.length()).mapNotNull { i -> a.optJSONArray(i)?.let { Play(it.getString(0), it.getLong(1), it.getDouble(2), it.getDouble(3)) } }
            }.orEmpty()
            val offsets = root.optJSONObject("lyricOffsets")?.let { o -> o.keys().asSequence().associateWith { o.optLong(it) } }.orEmpty()
            return BackupData(
                root.optJSONArray("liked").strs(), playlists, plays, root.optJSONArray("recent").strs(), offsets,
                settingsFromJson(root.optJSONObject("settings") ?: JSONObject()), songs,
            )
        } catch (e: Exception) {
            throw BackupException("This backup is damaged and could not be read.")
        }
    }

    /** Maps each id in the backup to a track on this phone: the same id, else the same song by fingerprint. */
    fun resolve(data: BackupData, tracks: List<Track>): Map<String, String> {
        val have = tracks.mapTo(HashSet()) { it.id }
        val out = HashMap<String, String>()
        for (id in referencedIds(data.liked, data.playlists.map { it.trackIds }, data.plays, data.recent, data.lyricOffsets.keys)) {
            if (id in have) { out[id] = id; continue }
            val fp = data.songs[id] ?: continue
            tracks.firstOrNull { t ->
                t.size == fp.size && t.title.equals(fp.title, true) && t.artist.equals(fp.artist, true) &&
                    abs(t.durationMs - fp.durationMs) <= DURATION_SLOP_MS
            }?.let { out[id] = it.id }
        }
        return out
    }

    /** Merges the backup into what the phone has; nothing the phone already has is removed. */
    fun merge(
        data: BackupData, tracks: List<Track>, liked: List<String>, playlists: List<Playlist>, plays: List<Play>,
        recent: List<String>, lyricOffsets: Map<String, Long>, saveCover: (ByteArray) -> String?,
        decode: (String) -> ByteArray? = { try { Base64.decode(it, Base64.DEFAULT) } catch (e: Exception) { null } },
    ): MergeResult {
        val map = resolve(data, tracks)
        val referenced = referencedIds(data.liked, data.playlists.map { it.trackIds }, data.plays, data.recent, data.lyricOffsets.keys)
        val skipped = referenced.count { it !in map }

        val likedSet = liked.toSet()
        val newLiked = data.liked.mapNotNull { map[it] }.filter { it !in likedSet }.distinct()

        val mergedPlaylists = ArrayList<Playlist>()
        val existingIds = playlists.mapTo(HashSet()) { it.id }
        fun cover(b: PlaylistBackup?): String? = b?.coverBase64?.let { c -> decode(c)?.let { saveCover(it) } }
        for (existing in playlists) {
            val b = data.playlists.firstOrNull { it.id == existing.id }
            if (b == null) { mergedPlaylists += existing; continue }
            val ids = (b.trackIds.mapNotNull { map[it] } + existing.trackIds).distinct()
            mergedPlaylists += Playlist(existing.id, b.name.ifBlank { existing.name }, ids, cover(b) ?: existing.cover)
        }
        for (b in data.playlists.distinctBy { it.id }) {
            if (b.id in existingIds) continue
            mergedPlaylists += Playlist(b.id, b.name, b.trackIds.mapNotNull { map[it] }.distinct(), cover(b))
        }

        val have = plays.mapTo(HashSet()) { it.trackId to it.at }
        val newPlays = data.plays.mapNotNull { p -> map[p.trackId]?.let { p.copy(trackId = it) } }.filter { have.add(it.trackId to it.at) }
        val mergedPlays = (plays + newPlays).sortedBy { it.at }.takeLast(MAX_PLAYS)

        val backupRecent = data.recent.mapNotNull { k ->
            val id = recentTrackId(k)
            if (id == null) k else map[id]?.let { TRACK_PREFIX + it }
        }
        val mergedRecent = (recent + backupRecent).distinct().take(MAX_RECENT)

        val mergedOffsets = lyricOffsets + data.lyricOffsets.mapNotNull { (k, v) -> map[k]?.let { it to v } }

        return MergeResult(
            liked + newLiked, mergedPlaylists, mergedPlays, mergedRecent, mergedOffsets, data.settings,
            restoredLikes = newLiked.size,
            restoredPlaylists = data.playlists.size,
            restoredPlays = newPlays.size,
            skippedSongs = skipped,
        )
    }

    private fun n(count: Int, one: String, many: String) = "$count ${if (count == 1) one else many}"

    fun summaryOfBackup(likes: Int, playlists: Int, plays: Int) =
        "Backed up ${n(playlists, "playlist", "playlists")}, ${n(likes, "like", "likes")} and ${n(plays, "play", "plays")}."

    fun summaryOfRestore(r: MergeResult): String {
        val base = "Restored ${n(r.restoredPlaylists, "playlist", "playlists")}, ${n(r.restoredLikes, "new like", "new likes")} and ${n(r.restoredPlays, "new play", "new plays")}."
        if (r.skippedSongs == 0) return base
        return "$base ${n(r.skippedSongs, "song", "songs")} from the backup ${if (r.skippedSongs == 1) "is not" else "are not"} on this phone and ${if (r.skippedSongs == 1) "was" else "were"} skipped."
    }

    private fun JSONArray?.strs(): List<String> =
        if (this == null) emptyList() else (0 until length()).mapNotNull { optString(it).takeIf { s -> s.isNotEmpty() } }

    private fun settingsToJson(v: Settings) = JSONObject()
        .put("onlineCovers", v.onlineCovers).put("onlineLyrics", v.onlineLyrics).put("crossfadeSec", v.crossfadeSec)
        .put("gapless", v.gapless).put("autoplay", v.autoplay).put("normalize", v.normalize).put("volumeLevel", v.volumeLevel)
        .put("mono", v.mono).put("eqEnabled", v.eqEnabled).put("eqPreset", v.eqPreset).put("eqBands", JSONArray(v.eqBands))

    private fun settingsFromJson(s: JSONObject) = Settings(
        onlineCovers = s.optBoolean("onlineCovers", true), onlineLyrics = s.optBoolean("onlineLyrics", true),
        crossfadeSec = s.optInt("crossfadeSec", 0).coerceIn(0, 12), gapless = s.optBoolean("gapless", true),
        autoplay = s.optBoolean("autoplay", true), normalize = s.optBoolean("normalize", true),
        volumeLevel = s.optString("volumeLevel", "normal"), mono = s.optBoolean("mono", false),
        eqEnabled = s.optBoolean("eqEnabled", false), eqPreset = s.optString("eqPreset", "Flat"),
        eqBands = s.optJSONArray("eqBands")?.let { a -> (0 until a.length()).map { a.optInt(it) } }.orEmpty(),
    )
}
