package app.midnight.player.scan

import java.nio.charset.Charset

/** Random access to a file's bytes, so MP4 files with their tags at the end can be read without loading them whole. */
interface ByteSource {
    val size: Long
    /** Reads up to [len] bytes at [pos]; returns how many were read (0 at the end). */
    fun read(pos: Long, buf: ByteArray, off: Int, len: Int): Int

    fun bytes(pos: Long, len: Int): ByteArray {
        val n = len.coerceAtMost((size - pos).coerceAtLeast(0).coerceAtMost(Int.MAX_VALUE.toLong()).toInt())
        val out = ByteArray(n)
        var got = 0
        while (got < n) {
            val r = read(pos + got, out, got, n - got)
            if (r <= 0) break
            got += r
        }
        return if (got == n) out else out.copyOf(got)
    }
}

class ArraySource(private val data: ByteArray) : ByteSource {
    override val size: Long get() = data.size.toLong()
    override fun read(pos: Long, buf: ByteArray, off: Int, len: Int): Int {
        if (pos >= data.size) return 0
        val n = minOf(len, data.size - pos.toInt())
        System.arraycopy(data, pos.toInt(), buf, off, n)
        return n
    }
}

data class Tags(
    val title: String = "",
    val artist: String = "",
    val album: String = "",
    val genre: String = "",
    val bpm: Int? = null,
    val lyrics: String? = null,
    val durationMs: Long = 0,
    val picture: ByteArray? = null,
    val pictureMime: String? = null,
    val replayGainDb: Double? = null,
)

/**
 * Reads tags and embedded cover art from FLAC (Vorbis comments + PICTURE), MP3 (ID3v2.2-2.4) and MP4/M4A (iTunes
 * ilst atoms). Pure Kotlin so it runs in unit tests; the scanner adds Android's duration reading on top.
 */
object TagReader {
    private const val MAX_PICTURE = 16 * 1024 * 1024
    private const val MAX_BLOCK = 24 * 1024 * 1024
    private val LATIN1: Charset = Charsets.ISO_8859_1

    fun read(src: ByteSource): Tags {
        if (src.size < 8) return Tags()
        val head = src.bytes(0, 12)
        val id3 = String(head, 0, 3, LATIN1) == "ID3"
        if (id3) {
            val tagSize = 10 + syncsafe(head, 6) + if (head[5].toInt() and 0x10 != 0) 10 else 0
            val tags = readId3(src)
            // A FLAC file can carry an ID3 tag in front; its own Vorbis comments win
            if (tagSize + 4 <= src.size && String(src.bytes(tagSize.toLong(), 4), LATIN1) == "fLaC") {
                return merge(readFlac(src, tagSize.toLong() + 4), tags)
            }
            return tags
        }
        if (String(head, 0, 4, LATIN1) == "fLaC") return readFlac(src, 4)
        if (String(head, 4, 4, LATIN1) == "ftyp") return readMp4(src)
        return Tags()
    }

    private fun merge(a: Tags, b: Tags) = Tags(
        title = a.title.ifEmpty { b.title }, artist = a.artist.ifEmpty { b.artist },
        album = a.album.ifEmpty { b.album }, genre = a.genre.ifEmpty { b.genre }, bpm = a.bpm ?: b.bpm,
        lyrics = a.lyrics ?: b.lyrics, durationMs = if (a.durationMs > 0) a.durationMs else b.durationMs,
        picture = a.picture ?: b.picture, pictureMime = if (a.picture != null) a.pictureMime else b.pictureMime,
        replayGainDb = a.replayGainDb ?: b.replayGainDb,
    )

    // ---- FLAC ----

    private fun readFlac(src: ByteSource, start: Long): Tags {
        var pos = start
        val fields = LinkedHashMap<String, MutableList<String>>()
        var duration = 0L
        var picture: ByteArray? = null
        var mime: String? = null
        var pictureIsFront = false
        while (pos + 4 <= src.size) {
            val h = src.bytes(pos, 4)
            if (h.size < 4) break
            val last = h[0].toInt() and 0x80 != 0
            val type = h[0].toInt() and 0x7F
            val len = u24(h, 1)
            pos += 4
            when (type) {
                0 -> {
                    val b = src.bytes(pos, minOf(len, 34))
                    if (b.size >= 18) {
                        val rate = (u8(b, 10) shl 12) or (u8(b, 11) shl 4) or (u8(b, 12) shr 4)
                        val total = ((u8(b, 13).toLong() and 0x0F) shl 32) or
                            (u8(b, 14).toLong() shl 24) or (u8(b, 15).toLong() shl 16) or
                            (u8(b, 16).toLong() shl 8) or u8(b, 17).toLong()
                        if (rate > 0) duration = total * 1000 / rate
                    }
                }
                4 -> if (len <= MAX_BLOCK) readVorbis(src.bytes(pos, len), fields)
                6 -> if (len <= MAX_PICTURE + 4096 && (picture == null || !pictureIsFront)) {
                    val p = parseFlacPicture(src.bytes(pos, len))
                    if (p != null) {
                        picture = p.third; mime = p.second; pictureIsFront = p.first == 3
                    }
                }
            }
            pos += len
            if (last) break
        }
        fun f(vararg keys: String) = keys.firstNotNullOfOrNull { k -> fields[k]?.filter { it.isNotBlank() }?.takeIf { it.isNotEmpty() } }
        return Tags(
            title = f("TITLE")?.first().orEmpty().trim(),
            artist = f("ARTIST", "ALBUMARTIST", "ALBUM ARTIST")?.joinToString("; ")?.trim().orEmpty(),
            album = f("ALBUM")?.first().orEmpty().trim(),
            genre = f("GENRE")?.joinToString("; ")?.trim().orEmpty(),
            bpm = f("BPM", "TBPM", "TEMPO")?.first()?.let(::parseBpm),
            lyrics = f("LYRICS", "UNSYNCEDLYRICS", "UNSYNCED LYRICS", "SYNCEDLYRICS")?.first()?.takeIf { it.isNotBlank() },
            durationMs = duration,
            picture = picture,
            pictureMime = mime,
            replayGainDb = f("REPLAYGAIN_TRACK_GAIN")?.first()?.let(::parseReplayGain),
        )
    }

    private fun readVorbis(b: ByteArray, out: MutableMap<String, MutableList<String>>) {
        var p = 0
        fun le32(): Int {
            if (p + 4 > b.size) return -1
            val v = u8(b, p) or (u8(b, p + 1) shl 8) or (u8(b, p + 2) shl 16) or (u8(b, p + 3) shl 24)
            p += 4
            return v
        }
        val vendor = le32()
        if (vendor < 0 || p + vendor > b.size) return
        p += vendor
        val count = le32()
        repeat(count.coerceIn(0, 10_000)) {
            val len = le32()
            if (len < 0 || p + len > b.size) return
            val entry = String(b, p, len, Charsets.UTF_8)
            p += len
            val eq = entry.indexOf('=')
            if (eq > 0) out.getOrPut(entry.substring(0, eq).uppercase()) { mutableListOf() }.add(entry.substring(eq + 1))
        }
    }

    /** (picture type, mime, data) of a FLAC PICTURE block. */
    internal fun parseFlacPicture(b: ByteArray): Triple<Int, String, ByteArray>? {
        if (b.size < 32) return null
        var p = 0
        fun be32(): Int {
            val v = (u8(b, p) shl 24) or (u8(b, p + 1) shl 16) or (u8(b, p + 2) shl 8) or u8(b, p + 3)
            p += 4
            return v
        }
        val type = be32()
        val mimeLen = be32()
        if (mimeLen < 0 || p + mimeLen > b.size) return null
        val mime = String(b, p, mimeLen, LATIN1); p += mimeLen
        val descLen = be32()
        if (descLen < 0 || p + descLen + 20 > b.size) return null
        p += descLen + 16
        val dataLen = be32()
        if (dataLen <= 0 || p + dataLen > b.size) return null
        return Triple(type, mime, b.copyOfRange(p, p + dataLen))
    }

    // ---- ID3v2 ----

    private fun readId3(src: ByteSource): Tags {
        val h = src.bytes(0, 10)
        val major = u8(h, 3)
        val flags = u8(h, 5)
        val size = syncsafe(h, 6)
        if (major !in 2..4 || size <= 0 || size > MAX_BLOCK) return Tags()
        var body = src.bytes(10, size)
        if (major < 4 && flags and 0x80 != 0) body = unsync(body)
        var p = 0
        if (flags and 0x40 != 0 && major >= 3) {
            val ext = if (major == 4) syncsafe(body, 0) else be32(body, 0) + 4
            p = ext.coerceIn(0, body.size)
        }
        val text = HashMap<String, String>()
        var lyrics: String? = null
        var picture: ByteArray? = null
        var mime: String? = null
        var pictureIsFront = false
        var replayGainDb: Double? = null
        while (true) {
            val idLen = if (major == 2) 3 else 4
            val hdr = if (major == 2) 6 else 10
            if (p + hdr > body.size) break
            val id = String(body, p, idLen, LATIN1)
            if (id[0] == '\u0000') break
            val len = when (major) {
                2 -> u24(body, p + 3)
                3 -> be32(body, p + 4)
                else -> syncsafe(body, p + 4)
            }
            val fflags = if (major == 2) 0 else u8(body, p + 9)
            p += hdr
            if (len < 0 || p + len > body.size) break
            var data = body.copyOfRange(p, p + len)
            p += len
            if (major == 4) {
                if (fflags and 0x02 != 0) data = unsync(data)
                if (fflags and 0x01 != 0 && data.size >= 4) data = data.copyOfRange(4, data.size)
            }
            if (major == 3 && fflags and 0xC0 != 0) continue // compressed or encrypted frame
            when (id) {
                "TIT2", "TT2" -> text["title"] = textFrame(data)
                "TPE1", "TP1" -> text["artist"] = textFrame(data)
                "TPE2", "TP2" -> text["albumartist"] = textFrame(data)
                "TALB", "TAL" -> text["album"] = textFrame(data)
                "TCON", "TCO" -> text["genre"] = id3Genre(textFrame(data))
                "TBPM", "TBP" -> text["bpm"] = textFrame(data)
                "TXXX", "TXX" -> txxxFrame(data)?.let { (desc, value) ->
                    if (desc.equals("REPLAYGAIN_TRACK_GAIN", ignoreCase = true) && replayGainDb == null) {
                        replayGainDb = parseReplayGain(value)
                    }
                }
                "USLT", "ULT" -> if (lyrics == null) lyrics = usltFrame(data)
                "APIC" -> if (data.size <= MAX_PICTURE && (picture == null || !pictureIsFront)) apicFrame(data, false)?.let {
                    picture = it.third; mime = it.second; pictureIsFront = it.first == 3
                }
                "PIC" -> if (data.size <= MAX_PICTURE && (picture == null || !pictureIsFront)) apicFrame(data, true)?.let {
                    picture = it.third; mime = it.second; pictureIsFront = it.first == 3
                }
            }
        }
        return Tags(
            title = text["title"].orEmpty(),
            artist = text["artist"].orEmpty().ifEmpty { text["albumartist"].orEmpty() }.replace('\u0000', ';').trim(';', ' '),
            album = text["album"].orEmpty(),
            genre = text["genre"].orEmpty(),
            bpm = text["bpm"]?.let(::parseBpm),
            lyrics = lyrics?.takeIf { it.isNotBlank() },
            picture = picture,
            pictureMime = mime,
            replayGainDb = replayGainDb,
        )
    }

    private fun charsetOf(enc: Int): Charset = when (enc) {
        1 -> Charsets.UTF_16
        2 -> Charsets.UTF_16BE
        3 -> Charsets.UTF_8
        else -> LATIN1
    }

    private fun decode(b: ByteArray, from: Int, to: Int, enc: Int): String =
        if (to <= from) "" else String(b, from, to - from, charsetOf(enc)).trimEnd('\u0000').trim()

    /** Index just past the string terminator starting at [from] (two zero bytes for UTF-16). */
    private fun terminatorEnd(b: ByteArray, from: Int, enc: Int): Pair<Int, Int> {
        if (enc == 1 || enc == 2) {
            var i = from
            while (i + 1 < b.size) {
                if (b[i].toInt() == 0 && b[i + 1].toInt() == 0) return i to i + 2
                i += 2
            }
            return b.size to b.size
        }
        var i = from
        while (i < b.size && b[i].toInt() != 0) i++
        return i to minOf(i + 1, b.size)
    }

    private fun textFrame(d: ByteArray): String {
        if (d.isEmpty()) return ""
        val enc = u8(d, 0)
        // Multiple values are separated by NUL in v2.4; keep them apart as "; "
        val s = String(d, 1, d.size - 1, charsetOf(enc)).trimEnd('\u0000')
        return s.split('\u0000').map { it.trim() }.filter { it.isNotEmpty() }.joinToString("; ")
    }

    private fun usltFrame(d: ByteArray): String? {
        if (d.size < 5) return null
        val enc = u8(d, 0)
        val (_, after) = terminatorEnd(d, 4, enc)
        return decode(d, after, d.size, enc)
    }

    private fun txxxFrame(d: ByteArray): Pair<String, String>? {
        if (d.size < 2) return null
        val enc = u8(d, 0)
        val (descEnd, after) = terminatorEnd(d, 1, enc)
        val desc = decode(d, 1, descEnd, enc)
        val value = decode(d, after, d.size, enc).substringBefore('\u0000').trim()
        return desc to value
    }

    private fun apicFrame(d: ByteArray, v22: Boolean): Triple<Int, String, ByteArray>? {
        if (d.size < 6) return null
        val enc = u8(d, 0)
        var p = 1
        val mime: String
        if (v22) {
            val fmt = String(d, 1, 3, LATIN1).uppercase()
            mime = if (fmt == "PNG") "image/png" else "image/jpeg"
            p = 4
        } else {
            val (end, after) = terminatorEnd(d, 1, 0)
            mime = String(d, 1, end - 1, LATIN1).ifEmpty { "image/jpeg" }
            p = after
        }
        if (p >= d.size) return null
        val type = u8(d, p); p++
        val (_, after) = terminatorEnd(d, p, enc)
        if (after >= d.size) return null
        return Triple(type, mime, d.copyOfRange(after, d.size))
    }

    private val ID3_GENRES = arrayOf(
        "Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz", "Metal", "New Age",
        "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno", "Industrial", "Alternative", "Ska",
        "Death Metal", "Pranks", "Soundtrack", "Euro-Techno", "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk", "Fusion",
        "Trance", "Classical", "Instrumental", "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise",
        "Alternative Rock", "Bass", "Soul", "Punk", "Space", "Meditative", "Instrumental Pop", "Instrumental Rock",
        "Ethnic", "Gothic", "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance", "Dream",
        "Southern Rock", "Comedy", "Cult", "Gangsta", "Top 40", "Christian Rap", "Pop/Funk", "Jungle",
        "Native American", "Cabaret", "New Wave", "Psychedelic", "Rave", "Showtunes", "Trailer", "Lo-Fi", "Tribal",
        "Acid Punk", "Acid Jazz", "Polka", "Retro", "Musical", "Rock & Roll", "Hard Rock",
    )

    /** "(17)", "17" or "(17)Rock" become "Rock"; anything else is kept as written. */
    internal fun id3Genre(raw: String): String {
        val m = Regex("""^\(?(\d{1,3})\)?(.*)$""").find(raw.trim()) ?: return raw.trim()
        val rest = m.groupValues[2].trim()
        if (rest.isNotEmpty()) return rest
        return m.groupValues[1].toInt().let { ID3_GENRES.getOrNull(it) } ?: raw.trim()
    }

    private fun unsync(b: ByteArray): ByteArray {
        val out = java.io.ByteArrayOutputStream(b.size)
        var i = 0
        while (i < b.size) {
            out.write(b[i].toInt())
            if (b[i].toInt() and 0xFF == 0xFF && i + 1 < b.size && b[i + 1].toInt() == 0) i++
            i++
        }
        return out.toByteArray()
    }

    // ---- MP4 ----

    private fun readMp4(src: ByteSource): Tags {
        val text = HashMap<String, String>()
        var picture: ByteArray? = null
        var mime: String? = null
        var duration = 0L
        var bpm: Int? = null
        var replayGainDb: Double? = null

        fun walk(start: Long, end: Long, depth: Int) {
            var pos = start
            while (pos + 8 <= end && depth < 8) {
                val h = src.bytes(pos, 16)
                if (h.size < 8) return
                var size = be32(h, 0).toLong() and 0xFFFFFFFFL
                val type = String(h, 4, 4, LATIN1)
                var header = 8
                if (size == 1L && h.size >= 16) {
                    size = be64(h, 8); header = 16
                } else if (size == 0L) {
                    size = end - pos
                }
                if (size < header || pos + size > end) return
                val body = pos + header
                val bodyLen = size - header
                when (type) {
                    "moov", "udta", "ilst", "trak", "mdia" -> walk(body, pos + size, depth + 1)
                    "meta" -> walk(body + 4, pos + size, depth + 1)
                    "mvhd" -> {
                        val b = src.bytes(body, 32)
                        if (b.size >= 20) {
                            val v1 = u8(b, 0) == 1
                            val scale = if (v1) be32(b, 20) else be32(b, 12)
                            val dur = if (v1 && b.size >= 32) be64(b, 24) else (be32(b, 16).toLong() and 0xFFFFFFFFL)
                            if (scale > 0) duration = dur * 1000 / scale
                        }
                    }
                    "©nam", "©ART", "aART", "©alb", "©gen", "gnre", "©lyr", "tmpo", "covr" -> {
                        if (bodyLen in 16..(MAX_PICTURE + 64).toLong()) {
                            val item = src.bytes(body, bodyLen.toInt())
                            val dSize = be32(item, 0)
                            if (dSize >= 16 && dSize <= item.size && String(item, 4, 4, LATIN1) == "data") {
                                val dataType = be32(item, 8) and 0xFFFFFF
                                val payload = item.copyOfRange(16, dSize)
                                when (type) {
                                    "covr" -> if (picture == null) {
                                        picture = payload; mime = if (dataType == 14) "image/png" else "image/jpeg"
                                    }
                                    "tmpo" -> if (payload.size >= 2) bpm = ((u8(payload, 0) shl 8) or u8(payload, 1)).takeIf { it > 0 }
                                    "gnre" -> if (payload.size >= 2) text["gnre"] = ID3_GENRES.getOrNull(((u8(payload, 0) shl 8) or u8(payload, 1)) - 1).orEmpty()
                                    else -> text[type] = String(payload, Charsets.UTF_8).trim()
                                }
                            }
                        }
                    }
                    "----" -> if (bodyLen in 24..65536L) {
                        val item = src.bytes(body, bodyLen.toInt())
                        var p = 0
                        var name = ""
                        var value = ""
                        while (p + 8 <= item.size) {
                            val subSize = be32(item, p)
                            val subType = String(item, p + 4, 4, LATIN1)
                            if (subSize < 8 || p + subSize > item.size) break
                            when (subType) {
                                "name" -> if (subSize > 12) name = String(item, p + 12, subSize - 12, Charsets.UTF_8).trim()
                                "data" -> if (subSize > 16) value = String(item, p + 16, subSize - 16, Charsets.UTF_8).trim()
                            }
                            p += subSize
                        }
                        if (name.equals("REPLAYGAIN_TRACK_GAIN", ignoreCase = true) && replayGainDb == null) {
                            replayGainDb = parseReplayGain(value)
                        }
                    }
                }
                pos += size
            }
        }
        walk(0, src.size, 0)
        return Tags(
            title = text["©nam"].orEmpty(),
            artist = text["©ART"].orEmpty().ifEmpty { text["aART"].orEmpty() },
            album = text["©alb"].orEmpty(),
            genre = text["©gen"].orEmpty().ifEmpty { text["gnre"].orEmpty() },
            bpm = bpm,
            lyrics = text["©lyr"]?.takeIf { it.isNotBlank() },
            durationMs = duration,
            picture = picture,
            pictureMime = mime,
            replayGainDb = replayGainDb,
        )
    }

    // ---- helpers ----

    internal fun parseReplayGain(s: String): Double? {
        val m = Regex("""^\s*([+-]?\d+(?:[.,]\d+)?)\s*(?:dB)?\s*$""", RegexOption.IGNORE_CASE).find(s) ?: return null
        val v = m.groupValues[1].replace(',', '.').toDoubleOrNull() ?: return null
        return v.takeIf { it.isFinite() && it in -60.0..60.0 }
    }

    internal fun parseBpm(s: String): Int? = s.trim().replace(',', '.').toDoubleOrNull()?.let { Math.round(it).toInt() }?.takeIf { it in 20..400 }
    private fun u8(b: ByteArray, i: Int) = b[i].toInt() and 0xFF
    private fun u24(b: ByteArray, i: Int) = (u8(b, i) shl 16) or (u8(b, i + 1) shl 8) or u8(b, i + 2)
    private fun be32(b: ByteArray, i: Int) = (u8(b, i) shl 24) or (u8(b, i + 1) shl 16) or (u8(b, i + 2) shl 8) or u8(b, i + 3)
    private fun be64(b: ByteArray, i: Int) = ((be32(b, i).toLong() and 0xFFFFFFFFL) shl 32) or (be32(b, i + 4).toLong() and 0xFFFFFFFFL)
    private fun syncsafe(b: ByteArray, i: Int) = (u8(b, i) shl 21) or (u8(b, i + 1) shl 14) or (u8(b, i + 2) shl 7) or u8(b, i + 3)
}
