package app.midnight.player.data

import android.content.Context
import android.net.Uri
import app.midnight.player.net.Online
import app.midnight.player.scan.Scanner
import app.midnight.player.taste.Lyrics
import app.midnight.player.taste.Mixes
import app.midnight.player.taste.Moods
import app.midnight.player.taste.Taste
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest
import java.time.LocalTime
import java.util.UUID

data class Folder(val uri: String, val name: String)

data class ScanState(
    val running: Boolean = false,
    val found: Int = 0,
    val message: String = "",
    val lastScan: Long = 0,
)

data class Settings(
    val onlineCovers: Boolean = true,
    val onlineLyrics: Boolean = true,
    /** Seconds the end of one song overlaps the start of the next; 0 is off. */
    val crossfadeSec: Int = 0,
    /** Songs follow each other with no gap; off leaves a short pause between them. */
    val gapless: Boolean = true,
    /** When the list ends, keep playing similar songs from the library. */
    val autoplay: Boolean = true,
    /** Even out loudness with the files' ReplayGain tags. */
    val normalize: Boolean = true,
    /** "loud", "normal" or "quiet": the loudness normalizing aims for. */
    val volumeLevel: String = "normal",
    val mono: Boolean = false,
    val eqEnabled: Boolean = false,
    /** Gain per equalizer band in millibels, as many as the phone's equalizer has bands. */
    val eqBands: List<Int> = emptyList(),
    val eqPreset: String = "Flat",
)

/** The whole library: songs, plays, likes, playlists and scan folders, kept as JSON files in the app's storage. */
class Library private constructor(private val context: Context) {
    companion object {
        @Volatile private var instance: Library? = null
        fun get(context: Context): Library = instance ?: synchronized(this) {
            instance ?: Library(context.applicationContext).also { instance = it }
        }

        fun hash(s: String): String = MessageDigest.getInstance("MD5").digest(s.toByteArray()).joinToString("") { "%02x".format(it) }
        private const val MAX_PLAYS = 5000
        private const val MAX_RECENT = 12
        private const val MAX_GONE = 3000
    }

    val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val dir = context.filesDir
    val coverDir = File(dir, "covers").apply { mkdirs() }
    val lyricsDir = File(dir, "lyrics").apply { mkdirs() }
    private val saveLock = Mutex()
    private val scanLock = Mutex()
    private var enrichJob: Job? = null

    private val _tracks = MutableStateFlow<List<Track>>(emptyList())
    val tracks: StateFlow<List<Track>> = _tracks
    private val _plays = MutableStateFlow<List<Play>>(emptyList())
    val plays: StateFlow<List<Play>> = _plays
    private val _liked = MutableStateFlow<List<String>>(emptyList())
    val liked: StateFlow<List<String>> = _liked

    /** Per-song shift of synced lyrics in ms (positive shows lines earlier), for lyrics timed to another version. */
    private val _lyricOffsets = MutableStateFlow<Map<String, Long>>(emptyMap())
    val lyricOffsets: StateFlow<Map<String, Long>> = _lyricOffsets
    private val _playlists = MutableStateFlow<List<Playlist>>(emptyList())
    val playlists: StateFlow<List<Playlist>> = _playlists
    private val _folders = MutableStateFlow<List<Folder>>(emptyList())
    val folders: StateFlow<List<Folder>> = _folders
    /** Recently played lists and songs, newest first: "mix:<id>", "playlist:<id>", "liked", "album:<name>", "track:<id>". */
    private val _recent = MutableStateFlow<List<String>>(emptyList())
    val recent: StateFlow<List<String>> = _recent
    private val _mixes = MutableStateFlow<List<Mix>>(emptyList())
    val mixes: StateFlow<List<Mix>> = _mixes
    private val _scan = MutableStateFlow(ScanState())
    val scan: StateFlow<ScanState> = _scan
    private val _settings = MutableStateFlow(Settings())
    val settings: StateFlow<Settings> = _settings
    /** Online lookups already tried ("cover:<artist|album>", "lyrics:<id>") so they are not asked again. */
    private val tried = HashSet<String>()

    /** Folders whose access grant is gone (revoked, or the folder was moved or deleted). */
    private val _lostFolders = MutableStateFlow<List<Folder>>(emptyList())
    val lostFolders: StateFlow<List<Folder>> = _lostFolders

    /** Songs that vanished from the library (folder removed or changed), kept so a re-added copy can take over their data. Newest last. */
    private var gone: List<Track> = emptyList()

    init {
        load()
        applyOnlineGate()
        checkFolderAccess()
        rebuildMixes()
    }

    private fun applyOnlineGate() {
        Online.coversAllowed = _settings.value.onlineCovers
        Online.lyricsAllowed = _settings.value.onlineLyrics
    }

    /** Compares the folders with the read grants Android still holds for this app. */
    fun checkFolderAccess() {
        val granted = try {
            context.contentResolver.persistedUriPermissions.filter { it.isReadPermission }.map { it.uri.toString() }.toSet()
        } catch (e: Exception) { emptySet() }
        _lostFolders.value = _folders.value.filter { it.uri !in granted }
    }

    fun track(id: String) = _tracks.value.firstOrNull { it.id == id }

    // ---- persistence ----

    private fun load() {
        readJson("tracks.json")?.let { j ->
            j.optJSONArray("tracks")?.let { arr ->
                _tracks.value = (0 until arr.length()).mapNotNull { arr.optJSONObject(it)?.toTrack() }
            }
            gone = j.optJSONArray("gone")?.let { arr -> (0 until arr.length()).mapNotNull { arr.optJSONObject(it)?.toTrack() } }.orEmpty()
        }
        readJson("plays.json")?.optJSONArray("plays")?.let { arr ->
            _plays.value = (0 until arr.length()).mapNotNull { i ->
                arr.optJSONArray(i)?.let { Play(it.getString(0), it.getLong(1), it.getDouble(2), it.getDouble(3)) }
            }
        }
        readJson("state.json")?.let { s ->
            _liked.value = s.optJSONArray("liked").strings()
            _recent.value = s.optJSONArray("recent").strings()
            _folders.value = s.optJSONArray("folders")?.let { a ->
                (0 until a.length()).mapNotNull { a.optJSONObject(it)?.let { o -> Folder(o.getString("uri"), o.optString("name")) } }
            }.orEmpty()
            _playlists.value = s.optJSONArray("playlists")?.let { a ->
                (0 until a.length()).mapNotNull { a.optJSONObject(it)?.toPlaylist() }
            }.orEmpty()
            _settings.value = Settings(
                onlineCovers = s.optBoolean("onlineCovers", true), onlineLyrics = s.optBoolean("onlineLyrics", true),
                crossfadeSec = s.optInt("crossfadeSec", 0).coerceIn(0, 12), gapless = s.optBoolean("gapless", true),
                autoplay = s.optBoolean("autoplay", true), normalize = s.optBoolean("normalize", true),
                volumeLevel = s.optString("volumeLevel", "normal"), mono = s.optBoolean("mono", false),
                eqEnabled = s.optBoolean("eqEnabled", false), eqPreset = s.optString("eqPreset", "Flat"),
                eqBands = s.optJSONArray("eqBands")?.let { a -> (0 until a.length()).map { a.optInt(it) } }.orEmpty(),
            )
            _scan.value = ScanState(lastScan = s.optLong("lastScan"))
            tried += s.optJSONArray("tried").strings()
            _lyricOffsets.value = s.optJSONObject("lyricOffsets")?.let { o -> o.keys().asSequence().associateWith { k -> o.optLong(k) } }.orEmpty()
        }
    }

    private fun readJson(name: String): JSONObject? = try {
        File(dir, name).takeIf { it.isFile }?.readText()?.let { JSONObject(it) }
    } catch (e: Exception) { null }

    private fun JSONArray?.strings(): List<String> = if (this == null) emptyList() else (0 until length()).mapNotNull { optString(it).takeIf { s -> s.isNotEmpty() } }

    private fun JSONObject.toTrack() = Track(
        id = getString("id"), title = optString("title"), artist = optString("artist"), album = optString("album"),
        genre = optString("genre"), durationMs = optLong("duration"), bpm = if (has("bpm")) optInt("bpm") else null,
        cover = optString("cover").takeIf { it.isNotEmpty() }, lyrics = optString("lyrics").takeIf { it.isNotEmpty() },
        feeling = optString("feeling").takeIf { it.isNotEmpty() }, folder = optString("folder"),
        modified = optLong("modified"), size = optLong("size"),
        replayGainDb = if (has("replayGainDb") && !isNull("replayGainDb")) optDouble("replayGainDb").takeIf { it.isFinite() } else null,
    )

    private fun Track.toJson() = JSONObject().apply {
        put("id", id); put("title", title); put("artist", artist); put("album", album); put("genre", genre)
        put("duration", durationMs); bpm?.let { put("bpm", it) }; cover?.let { put("cover", it) }
        lyrics?.let { put("lyrics", it) }; feeling?.let { put("feeling", it) }; put("folder", folder)
        put("modified", modified); put("size", size); replayGainDb?.let { put("replayGainDb", it) }
    }

    private fun writeAtomic(name: String, text: String) {
        val tmp = File(dir, "$name.tmp")
        tmp.writeText(text)
        tmp.renameTo(File(dir, name)).let { ok -> if (!ok) { File(dir, name).delete(); tmp.renameTo(File(dir, name)) } }
    }

    private fun saveTracks() = scope.launch {
        saveLock.withLock {
            writeAtomic("tracks.json", JSONObject().put("tracks", JSONArray(_tracks.value.map { it.toJson() }))
                .put("gone", JSONArray(gone.map { it.toJson() })).toString())
        }
    }

    private fun savePlays() = scope.launch {
        saveLock.withLock {
            val arr = JSONArray(_plays.value.map { JSONArray(listOf(it.trackId, it.at, it.listened, it.duration)) })
            writeAtomic("plays.json", JSONObject().put("plays", arr).toString())
        }
    }

    private fun saveState() = scope.launch {
        saveLock.withLock {
            val s = JSONObject()
            s.put("liked", JSONArray(_liked.value))
            s.put("recent", JSONArray(_recent.value))
            s.put("folders", JSONArray(_folders.value.map { JSONObject().put("uri", it.uri).put("name", it.name) }))
            s.put("playlists", JSONArray(_playlists.value.map { it.toJson() }))
            s.put("onlineCovers", _settings.value.onlineCovers)
            s.put("onlineLyrics", _settings.value.onlineLyrics)
            _settings.value.let { v ->
                s.put("crossfadeSec", v.crossfadeSec); s.put("gapless", v.gapless); s.put("autoplay", v.autoplay)
                s.put("normalize", v.normalize); s.put("volumeLevel", v.volumeLevel); s.put("mono", v.mono)
                s.put("eqEnabled", v.eqEnabled); s.put("eqPreset", v.eqPreset); s.put("eqBands", JSONArray(v.eqBands))
            }
            s.put("lastScan", _scan.value.lastScan)
            s.put("tried", JSONArray(synchronized(tried) { tried.toList() }))
            s.put("lyricOffsets", JSONObject(_lyricOffsets.value.mapValues { it.value }))
            writeAtomic("state.json", s.toString())
        }
    }

    // ---- folders and scanning ----

    fun addFolder(uri: Uri) {
        try {
            context.contentResolver.takePersistableUriPermission(uri, android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (e: SecurityException) { /* still readable this session */ }
        val name = Scanner.folderName(context, uri)
        if (_folders.value.none { it.uri == uri.toString() }) _folders.update { it + Folder(uri.toString(), name) }
        checkFolderAccess()
        saveState()
        scanNow()
    }

    fun removeFolder(folder: Folder) {
        _folders.update { list -> list.filter { it.uri != folder.uri } }
        try {
            context.contentResolver.releasePersistableUriPermission(Uri.parse(folder.uri), android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (e: Exception) { }
        val dropped = _tracks.value.filter { it.folder == folder.uri }
        gone = keepGone(gone, dropped)
        _tracks.update { list -> list.filter { it.folder != folder.uri } }
        checkFolderAccess()
        saveTracks(); saveState(); rebuildMixes()
    }

    /** Adds [more] to the gone list (newest last, no repeated ids), capped. */
    private fun keepGone(list: List<Track>, more: List<Track>): List<Track> {
        val ids = more.map { it.id }.toSet()
        return (list.filter { it.id !in ids } + more).takeLast(MAX_GONE)
    }

    /** Re-points likes, playlists, plays, recent entries and lyric offsets from old song ids to their new ids. */
    private fun applyMoved(moved: Map<String, String>) {
        _liked.update { l -> l.map { moved[it] ?: it }.distinct() }
        _playlists.update { all -> all.map { p -> p.copy(trackIds = p.trackIds.map { moved[it] ?: it }.distinct()) } }
        _plays.update { all -> all.map { p -> moved[p.trackId]?.let { p.copy(trackId = it) } ?: p } }
        _recent.update { r ->
            r.map { k -> if (k.startsWith("track:")) moved[k.removePrefix("track:")]?.let { "track:$it" } ?: k else k }.distinct()
        }
        _lyricOffsets.update { m ->
            val out = LinkedHashMap<String, Long>()
            for ((k, v) in m) if (k !in moved) out[k] = v
            for ((k, v) in m) moved[k]?.let { n -> if (n !in out) out[n] = v }
            out
        }
    }

    /** Sleep timer: 0 off, -1 stop at the end of the current song, else the wall-clock time (ms) to stop at. */
    private val _sleepAt = MutableStateFlow(0L)
    val sleepAt: StateFlow<Long> = _sleepAt
    fun setSleepTimer(minutes: Int) { _sleepAt.value = System.currentTimeMillis() + minutes * 60_000L }
    fun setSleepEndOfTrack() { _sleepAt.value = -1L }
    fun cancelSleepTimer() { _sleepAt.value = 0L }

    fun setSettings(s: Settings) {
        _settings.value = s
        applyOnlineGate()
        saveState()
        if (s.onlineCovers || s.onlineLyrics) enrich()
    }

    /** Reads every folder again: new and changed files get their tags and covers read, removed files drop out. */
    fun scanNow(): Job = scope.launch {
        checkFolderAccess()
        if (_folders.value.isEmpty()) return@launch
        scanLock.withLock {
            _scan.update { it.copy(running = true, found = 0, message = "Looking for music…") }
            val startedMs = android.os.SystemClock.elapsedRealtime()
            val before = _tracks.value.associateBy { it.id }
            val result = mutableListOf<Track>()
            var failed = 0
            for (folder in _folders.value) {
                val ok = Scanner(context, coverDir, lyricsDir).scan(Uri.parse(folder.uri), before) { t ->
                    result += t
                    _scan.update { it.copy(found = result.size, message = "Found ${result.size} songs") }
                }
                if (!ok) failed++
            }
            val seen = HashSet<String>()
            var deduped = result.filter { seen.add(it.id) }
            // Songs that moved (same file under a new id) take over the old ones' likes, playlists, plays and so on
            val newIds = deduped.filter { it.id !in before }
            val missing = before.values.filter { it.id !in seen }
            val candidates = (gone.filter { it.id !in seen && it.id !in before } + missing)
            val moved = if (failed == 0) matchMoved(candidates, newIds) else emptyMap()
            if (moved.isNotEmpty()) {
                val old = candidates.associateBy { it.id }
                val oldOf = moved.entries.associate { it.value to it.key }
                deduped = deduped.map { n ->
                    val o = oldOf[n.id]?.let { old[it] } ?: return@map n
                    n.copy(cover = n.cover ?: o.cover, lyrics = n.lyrics ?: o.lyrics, feeling = n.feeling ?: o.feeling)
                }
                applyMoved(moved)
                android.util.Log.i("Midnight", "remap: ${moved.size} songs moved")
            }
            // Failed folders must not turn their songs into "gone" ones; those stay as they were
            if (failed == 0) gone = keepGone(gone.filter { it.id !in moved && it.id !in seen }, missing.filter { it.id !in moved })
            _tracks.value = deduped.sortedWith(compareBy({ it.artist.lowercase() }, { it.album.lowercase() }, { it.title.lowercase() }))
            if (moved.isNotEmpty()) { savePlays() }
            val msg = when {
                failed > 0 && result.isEmpty() -> "Can't open the chosen folder. Remove it and add it again."
                result.isEmpty() -> "No music files in these folders. Add a folder that holds FLAC, MP3 or M4A files."
                else -> "${result.size} songs"
            }
            _scan.update { ScanState(running = false, found = result.size, message = msg, lastScan = System.currentTimeMillis()) }
            // One line per scan, so the time a big library takes can be read from the log
            android.util.Log.i("Midnight", "scan: ${result.size} songs (${result.count { before[it.id] === it }} unchanged) in ${android.os.SystemClock.elapsedRealtime() - startedMs} ms")
            saveTracks(); saveState()
            // The mixes were built from these same songs when the app opened; rebuild only if the scan changed them
            val changed = result.size != before.size || result.any { before[it.id] !== it }
            if (changed) rebuildMixes()
        }
        enrich()
    }

    /** Looks up missing covers (iTunes, then MusicBrainz) and lyrics (LRCLIB) in the background, by name only. */
    fun enrich() {
        if (enrichJob?.isActive == true) return
        enrichJob = scope.launch {
            val s = _settings.value
            if (s.onlineCovers) {
                val groups = _tracks.value.filter { it.cover == null && it.artistName.isNotBlank() }
                    .groupBy { "cover:${it.artistName.lowercase()}|${it.album.ifBlank { it.title }.lowercase()}" }
                for ((key, list) in groups) {
                    if (!_settings.value.onlineCovers) break
                    if (!synchronized(tried) { tried.add(key) }) continue
                    val first = list.first()
                    val bytes = Online.findCover(first.artistName, first.album, if (first.album.isBlank()) first.title else "")
                    val file = bytes?.let { Scanner.saveCover(coverDir, it) }
                    if (file != null) {
                        val ids = list.map { it.id }.toSet()
                        _tracks.update { all -> all.map { if (it.id in ids) it.copy(cover = file) else it } }
                        saveTracks()
                    }
                }
                saveState()
            }
            if (s.onlineLyrics) {
                var changed = 0
                for (t in _tracks.value.filter { it.lyrics == null }) {
                    if (!_settings.value.onlineLyrics) break
                    if (fetchLyrics(t) != null) changed++
                    if (changed > 0 && changed % 25 == 0) rebuildMixes()
                }
                saveState()
                if (changed > 0) rebuildMixes()
            }
        }
    }

    /** LRCLIB lookup for one song, saved with its feeling. Returns the lyrics text or null. */
    private fun fetchLyrics(t: Track): String? {
        val key = "lyrics:${t.id}"
        if (!synchronized(tried) { tried.add(key) }) return null
        val found = Online.findLyrics(t.artistName, t.title, t.album, t.durationMs / 1000) ?: return null
        val text = found.synced ?: found.plain ?: if (found.instrumental) "[instrumental]" else return null
        val file = File(lyricsDir, hash(t.id) + ".lrc").apply { writeText(text) }
        val feeling = if (found.instrumental) null else Moods.lyricFeeling(found.plain ?: Lyrics.parse(text).plainText)
        _tracks.update { all -> all.map { if (it.id == t.id) it.copy(lyrics = file.path, feeling = feeling ?: it.feeling) else it } }
        saveTracks()
        return text
    }

    /** Embedded or saved lyrics, else LRCLIB (when allowed). Null when there are none. */
    suspend fun lyricsFor(id: String): Lyrics? = withContext(Dispatchers.IO) {
        val t = track(id) ?: return@withContext null
        val own = t.lyrics?.let { File(it).takeIf { f -> f.isFile }?.readText() }
        val text = own ?: if (_settings.value.onlineLyrics) fetchLyrics(t).also { saveState() } else null
        if (text == null || text == "[instrumental]") return@withContext null
        val parsed = Lyrics.parse(text).takeIf { it.lines.isNotEmpty() } ?: return@withContext null
        // The file's lyrics come first; when they are plain text, LRCLIB may have the same song synced
        if (!parsed.synced && _settings.value.onlineLyrics && synchronized(tried) { tried.add("synced:${t.id}") }) {
            val synced = Online.findLyrics(t.artistName, t.title, t.album, t.durationMs / 1000)?.synced
            saveState()
            if (synced != null) {
                val lrc = Lyrics.parse(synced)
                if (lrc.synced) {
                    val file = File(lyricsDir, hash(t.id) + ".lrc").apply { writeText(synced) }
                    _tracks.update { all -> all.map { if (it.id == t.id) it.copy(lyrics = file.path) else it } }
                    saveTracks()
                    return@withContext lrc
                }
            }
        }
        parsed
    }

    fun nudgeLyrics(id: String, deltaMs: Long) {
        _lyricOffsets.update { m ->
            val v = ((m[id] ?: 0L) + deltaMs).coerceIn(-30_000L, 30_000L)
            if (v == 0L) m - id else m + (id to v)
        }
        saveState()
    }

    fun resetLyricsOffset(id: String) {
        _lyricOffsets.update { it - id }
        saveState()
    }

    // ---- listening ----

    /** Plays under two seconds are mis-taps and are not kept. */
    fun recordPlay(trackId: String, startedAt: Long, listenedSec: Double, durationSec: Double) {
        if (listenedSec < Taste.MIN_PLAY_SECONDS) return
        _plays.update { (it + Play(trackId, startedAt, listenedSec, durationSec)).takeLast(MAX_PLAYS) }
        savePlays()
    }

    fun markRecent(key: String) {
        _recent.update { (listOf(key) + it.filter { k -> k != key }).take(MAX_RECENT) }
        saveState()
    }

    private var mixJob: Job? = null
    /** New each time the app opens (see [newMixes]), so a reload brings new mixes; kept for the session so a rebuild
     *  after a scan or a like does not reshuffle the lists being looked at. */
    private var mixSeed = System.currentTimeMillis()

    /** A fresh set of mixes. The process (and this object) can outlive the screen, so the app calls this on open. */
    fun newMixes() {
        mixSeed = System.currentTimeMillis()
        rebuildMixes()
    }

    /** Builds the made-for-you lists in the background; a newer request replaces one still running. */
    fun rebuildMixes() {
        mixJob?.cancel()
        mixJob = scope.launch {
            val startedMs = android.os.SystemClock.elapsedRealtime()
            val taste = Taste(_tracks.value, _plays.value, System.currentTimeMillis() / 1000, _liked.value.toSet())
            kotlinx.coroutines.yield()   // stop here if a newer build replaced this one
            val built = Mixes.build(taste, mixSeed, LocalTime.now().hour)
            kotlinx.coroutines.yield()
            _mixes.value = built
            android.util.Log.i("Midnight", "mixes: ${_mixes.value.size} from ${_tracks.value.size} songs in ${android.os.SystemClock.elapsedRealtime() - startedMs} ms")
        }
    }

    // ---- likes and playlists ----

    fun toggleLike(id: String) {
        _liked.update { if (id in it) it - id else listOf(id) + it }
        saveState()
    }

    fun createPlaylist(name: String, first: String? = null): Playlist {
        val p = Playlist(UUID.randomUUID().toString(), name.ifBlank { "My playlist #${_playlists.value.size + 1}" }, listOfNotNull(first))
        _playlists.update { it + p }
        saveState()
        return p
    }

    fun addToPlaylist(playlistId: String, trackId: String) {
        _playlists.update { all -> all.map { if (it.id == playlistId && trackId !in it.trackIds) it.copy(trackIds = it.trackIds + trackId) else it } }
        saveState()
    }

    fun removeFromPlaylist(playlistId: String, trackId: String) {
        _playlists.update { all -> all.map { if (it.id == playlistId) it.copy(trackIds = it.trackIds - trackId) else it } }
        saveState()
    }

    private val coverSeq = HashMap<String, Long>()

    fun renamePlaylist(id: String, name: String) {
        _playlists.update { it.renamed(id, name) }
        saveState()
    }

    fun setPlaylistTracks(id: String, ids: List<String>) {
        _playlists.update { it.withTracks(id, ids) }
        saveState()
    }

    fun setPlaylistCover(id: String, uri: Uri?) {
        val seq = synchronized(coverSeq) {
            val next = (coverSeq[id] ?: 0L) + 1L
            coverSeq[id] = next
            next
        }
        if (uri == null) {
            _playlists.update { it.withCover(id, null) }
            saveState()
            return
        }
        scope.launch {
            val bytes = try {
                context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            } catch (_: Exception) {
                null
            } ?: return@launch
            val path = try {
                Scanner.saveCover(coverDir, bytes)
            } catch (_: Exception) {
                null
            } ?: return@launch
            if (synchronized(coverSeq) { coverSeq[id] == seq }) {
                _playlists.update { it.withCover(id, path) }
                saveState()
            }
        }
    }

    fun deletePlaylist(playlistId: String) {
        synchronized(coverSeq) { coverSeq.remove(playlistId) }
        _playlists.update { all -> all.filter { it.id != playlistId } }
        _recent.update { it - "playlist:$playlistId" }
        saveState()
    }

    // ---- backup ----

    /** The backup file's text. Reads cover files, so call it off the main thread. */
    fun exportBackup(): String = Backup.build(
        _tracks.value, _liked.value, _playlists.value, _plays.value, _recent.value, _lyricOffsets.value, _settings.value,
        readCover = { path -> try { File(path).takeIf { it.isFile }?.readBytes() } catch (e: Exception) { null } },
    )

    fun backupSummary(): String = Backup.summaryOfBackup(_liked.value.size, _playlists.value.size, _plays.value.size)

    /** Merges a backup into the library and returns what was restored; throws BackupException with a plain message. */
    fun importBackup(json: String): String {
        val data = Backup.parse(json)
        val merged = Backup.merge(
            data, _tracks.value, _liked.value, _playlists.value, _plays.value, _recent.value, _lyricOffsets.value,
            saveCover = { bytes -> try { Scanner.saveCover(coverDir, bytes) } catch (e: Exception) { null } },
        )
        _liked.value = merged.liked
        _playlists.value = merged.playlists
        _plays.value = merged.plays
        _recent.value = merged.recent
        _lyricOffsets.value = merged.lyricOffsets
        _settings.value = merged.settings
        applyOnlineGate()
        savePlays(); saveState()
        rebuildMixes()
        return Backup.summaryOfRestore(merged)
    }
}

internal fun JSONObject.toPlaylist(): Playlist = Playlist(
    id = getString("id"),
    name = getString("name"),
    trackIds = optJSONArray("tracks")?.let { a ->
        (0 until a.length()).mapNotNull { a.optString(it).takeIf { s -> s.isNotEmpty() } }
    }.orEmpty(),
    cover = if (has("cover") && !isNull("cover")) optString("cover").takeIf { it.isNotEmpty() } else null,
)

internal fun Playlist.toJson(): JSONObject = JSONObject().apply {
    put("id", id)
    put("name", name)
    put("tracks", JSONArray(trackIds))
    cover?.let { put("cover", it) }
}

internal fun List<Playlist>.renamed(id: String, name: String): List<Playlist> {
    val clean = name.trim()
    if (clean.isEmpty()) return this
    return map { if (it.id == id) it.copy(name = clean) else it }
}

internal fun List<Playlist>.withTracks(id: String, ids: List<String>): List<Playlist> {
    val clean = ids.distinct()
    return map { if (it.id == id) it.copy(trackIds = clean) else it }
}

internal fun List<Playlist>.withCover(id: String, cover: String?): List<Playlist> =
    map { if (it.id == id) it.copy(cover = cover) else it }
