package app.midnight.player

import app.midnight.player.scan.ArraySource
import app.midnight.player.scan.TagReader
import app.midnight.player.scan.Tags
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.io.ByteArrayOutputStream

class TagReaderTest {
    @Test
    fun flacReadsStreamInfoVorbisCommentsAndPreferredFrontCover() {
        val backCover = byteArrayOf(1, 2, 3, 4)
        val frontCover = byteArrayOf(9, 8, 7, 6, 5)
        val bytes = buildFlac(
            sampleRate = 44_100,
            totalSamples = 44_100L * 185L,
            comments = listOf(
                "TITLE" to "Midnight Signal",
                "ARTIST" to "Artist One",
                "ARTIST" to "Artist Two",
                "ALBUM" to "After Hours",
                "GENRE" to "Synthwave",
                "BPM" to "128",
                "REPLAYGAIN_TRACK_GAIN" to "-6.54 dB",
                "UNSYNCEDLYRICS" to "Line one\nLine two",
            ),
            pictures = listOf(
                FlacPic(type = 4, mime = "image/jpeg", data = backCover),
                FlacPic(type = 3, mime = "image/png", data = frontCover),
                FlacPic(type = 0, mime = "image/gif", data = byteArrayOf(7, 7)),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("Midnight Signal", tags.title)
        assertEquals("Artist One; Artist Two", tags.artist)
        assertEquals("After Hours", tags.album)
        assertEquals("Synthwave", tags.genre)
        assertEquals(128, tags.bpm)
        assertEquals(-6.54, tags.replayGainDb ?: Double.NaN, 1e-6)
        assertEquals("Line one\nLine two", tags.lyrics)
        assertEquals(185_000L, tags.durationMs)
        assertEquals("image/png", tags.pictureMime)
        assertArrayEquals(frontCover, tags.picture)
    }

    @Test
    fun flacKeepsFirstFrontCoverOverLaterPictures() {
        val frontCover = byteArrayOf(10, 20, 30)
        val otherCover = byteArrayOf(40, 50, 60)
        val bytes = buildFlac(
            sampleRate = 48_000,
            totalSamples = 48_000L * 60L,
            comments = listOf("TITLE" to "Cover Order", "LYRICS" to "Verse 1"),
            pictures = listOf(
                FlacPic(type = 3, mime = "image/png", data = frontCover),
                FlacPic(type = 4, mime = "image/jpeg", data = otherCover),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("Verse 1", tags.lyrics)
        assertEquals(60_000L, tags.durationMs)
        assertEquals("image/png", tags.pictureMime)
        assertArrayEquals(frontCover, tags.picture)
    }

    @Test
    fun id3v23ReadsPlainSizesLatin1Utf16BomNumericGenreAndApic() {
        // Payload over 127 bytes ensures plain big-endian v2.3 sizes differ from syncsafe
        val coverBytes = ByteArray(200) { (it and 0xFF).toByte() }
        val bytes = buildId3(
            version = 3,
            frames = listOf(
                "TIT2" to id3TextPayload(enc = 1, text = "Café Lumière"),
                "TPE1" to id3TextPayload(enc = 0, text = "Neon Echo"),
                "TALB" to id3TextPayload(enc = 1, text = "Glass City", littleEndian = true),
                "TCON" to id3TextPayload(enc = 0, text = "(17)"),
                "TBPM" to id3TextPayload(enc = 0, text = "124"),
                "USLT" to id3UsltPayload(enc = 1, lang = "eng", desc = "Main", lyrics = "Hold on tonight"),
                "APIC" to id3ApicPayload(enc = 0, mime = "image/jpeg", picType = 3, desc = "Front", data = coverBytes),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("Café Lumière", tags.title)
        assertEquals("Neon Echo", tags.artist)
        assertEquals("Glass City", tags.album)
        assertEquals("Rock", tags.genre)
        assertEquals(124, tags.bpm)
        assertEquals("Hold on tonight", tags.lyrics)
        assertEquals(0L, tags.durationMs)
        assertEquals("image/jpeg", tags.pictureMime)
        assertArrayEquals(coverBytes, tags.picture)
    }

    @Test
    fun id3v24ReadsSyncsafeSizesUtf8MultiArtistAndPrefersFrontCover() {
        val longLyrics = ("Line of synced feeling\n").repeat(10).trimEnd() // > 127 bytes to exercise syncsafe sizes
        val backBytes = byteArrayOf(1, 3, 5, 7)
        val frontBytes = byteArrayOf(2, 4, 6, 8, 10)
        val bytes = buildId3(
            version = 4,
            frames = listOf(
                "TIT2" to id3TextPayload(enc = 3, text = "Night Drive — Pt. 2"),
                "TPE1" to id3TextPayload(enc = 3, text = "Alpha\u0000Beta"),
                "TALB" to id3TextPayload(enc = 3, text = "Overdrive"),
                "TCON" to id3TextPayload(enc = 3, text = "(13)"),
                "TBPM" to id3TextPayload(enc = 3, text = "138.4"),
                "USLT" to id3UsltPayload(enc = 3, lang = "eng", desc = "", lyrics = longLyrics),
                "APIC" to id3ApicPayload(enc = 3, mime = "image/jpeg", picType = 4, desc = "Back", data = backBytes),
                "APIC" to id3ApicPayload(enc = 3, mime = "image/png", picType = 3, desc = "Front", data = frontBytes),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("Night Drive — Pt. 2", tags.title)
        assertEquals("Alpha; Beta", tags.artist)
        assertEquals("Overdrive", tags.album)
        assertEquals("Pop", tags.genre)
        assertEquals(138, tags.bpm)
        assertEquals(longLyrics, tags.lyrics)
        assertEquals(0L, tags.durationMs)
        assertEquals("image/png", tags.pictureMime)
        assertArrayEquals(frontBytes, tags.picture)
    }

    @Test
    fun mp4ReadsMvhdDurationIlstAtomsAndCoverArt() {
        val jpegCover = byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 0xFF.toByte(), 0xE0.toByte(), 1, 2)
        val bytes = buildMp4(
            timescale = 44_100,
            duration = 44_100 * 95,
            items = listOf(
                Mp4Item("\u00A9nam", 1, "Daybreak".toByteArray(Charsets.UTF_8)),
                Mp4Item("\u00A9ART", 1, "Solstice".toByteArray(Charsets.UTF_8)),
                Mp4Item("\u00A9alb", 1, "Horizon".toByteArray(Charsets.UTF_8)),
                Mp4Item("\u00A9gen", 1, "Electronic".toByteArray(Charsets.UTF_8)),
                Mp4Item("\u00A9lyr", 1, "Sunrise over water".toByteArray(Charsets.UTF_8)),
                Mp4Item("tmpo", 21, u16be(122)),
                Mp4Item("covr", 13, jpegCover),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("Daybreak", tags.title)
        assertEquals("Solstice", tags.artist)
        assertEquals("Horizon", tags.album)
        assertEquals("Electronic", tags.genre)
        assertEquals(122, tags.bpm)
        assertEquals("Sunrise over water", tags.lyrics)
        assertEquals(95_000L, tags.durationMs)
        assertEquals("image/jpeg", tags.pictureMime)
        assertArrayEquals(jpegCover, tags.picture)
    }

    @Test
    fun mp4RecognizesPngCoverAndNumericGnre() {
        val pngCover = byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A)
        val bytes = buildMp4(
            timescale = 1_000,
            duration = 12_345,
            items = listOf(
                Mp4Item("\u00A9nam", 1, "PNG Song".toByteArray(Charsets.UTF_8)),
                Mp4Item("gnre", 0, u16be(18)), // 1-based ID3 genre: 18 -> index 17 ("Rock")
                Mp4Item("covr", 14, pngCover),
            ),
        )

        val tags = TagReader.read(ArraySource(bytes))
        assertEquals("PNG Song", tags.title)
        assertEquals("Rock", tags.genre)
        assertEquals(12_345L, tags.durationMs)
        assertEquals("image/png", tags.pictureMime)
        assertArrayEquals(pngCover, tags.picture)
    }

    @Test
    fun truncatedAndGarbageInputsReturnEmptyTagsWithoutThrowing() {
        val inputs = listOf(
            ByteArray(0),
            "not an audio file at all".toByteArray(),
            "fLaC".toByteArray(Charsets.ISO_8859_1) + byteArrayOf(0x80.toByte(), 0x00, 0x22, 0x00, 0x00),
            "ID3".toByteArray(Charsets.ISO_8859_1) + byteArrayOf(3, 0, 0, 0, 0, 1, 0) + "TIT2".toByteArray(Charsets.ISO_8859_1),
            "ID3".toByteArray(Charsets.ISO_8859_1) + byteArrayOf(4, 0, 0, 0, 0, 0, 0x20) +
                "TIT2".toByteArray(Charsets.ISO_8859_1) + byteArrayOf(0, 0, 5, 0, 0, 0),
            byteArrayOf(0, 0, 0, 12) + "ftypM4A ".toByteArray(Charsets.ISO_8859_1) + byteArrayOf(0, 0, 0, 8),
        )

        for (raw in inputs) {
            val tags = TagReader.read(ArraySource(raw))
            assertEmptyTags(tags)
        }
    }

    @Test
    fun internalGenreAndBpmHelpersParseExpectedFormats() {
        assertEquals("Rock", TagReader.id3Genre("(17)"))
        assertEquals("Rock", TagReader.id3Genre("17"))
        assertEquals("Rock", TagReader.id3Genre("(17)Rock"))
        assertEquals("Synthwave", TagReader.id3Genre("Synthwave"))
        assertEquals("(999)", TagReader.id3Genre("(999)"))

        assertEquals(128, TagReader.parseBpm("128.4"))
        assertEquals(129, TagReader.parseBpm("128,6"))
        assertEquals(120, TagReader.parseBpm(" 120 "))
        assertNull(TagReader.parseBpm("19"))
        assertNull(TagReader.parseBpm("401"))
        assertNull(TagReader.parseBpm("fast"))

        assertEquals(-6.54, TagReader.parseReplayGain("-6.54 dB") ?: Double.NaN, 1e-6)
        assertEquals(1.2, TagReader.parseReplayGain("+1.2 dB") ?: Double.NaN, 1e-6)
        assertEquals(-3.0, TagReader.parseReplayGain(" -3.0 ") ?: Double.NaN, 1e-6)
        assertNull(TagReader.parseReplayGain("garbage"))
        assertNull(TagReader.parseReplayGain(""))
        assertNull(TagReader.parseReplayGain("-6.54 dB extra"))
    }

    @Test
    fun id3TxxxAndMp4FreeformReadReplayGainTrackGain() {
        val id3Bytes = buildId3(
            version = 4,
            frames = listOf(
                "TIT2" to id3TextPayload(enc = 3, text = "Loud Song"),
                "TXXX" to id3TxxxPayload(enc = 3, desc = "REPLAYGAIN_TRACK_GAIN", value = "-7.25 dB"),
            ),
        )
        val id3Tags = TagReader.read(ArraySource(id3Bytes))
        assertEquals("Loud Song", id3Tags.title)
        assertEquals(-7.25, id3Tags.replayGainDb ?: Double.NaN, 1e-6)

        val mp4Freeform = buildMp4Freeform(
            mean = "com.apple.iTunes",
            name = "REPLAYGAIN_TRACK_GAIN",
            value = "+1.2 dB",
        )
        val mp4Bytes = buildMp4Raw(
            timescale = 44_100,
            duration = 44_100 * 60,
            ilstChildren = listOf(mp4Freeform),
        )
        val mp4Tags = TagReader.read(ArraySource(mp4Bytes))
        assertEquals(1.2, mp4Tags.replayGainDb ?: Double.NaN, 1e-6)
    }

    private fun assertEmptyTags(tags: Tags) {
        assertEquals("", tags.title)
        assertEquals("", tags.artist)
        assertEquals("", tags.album)
        assertEquals("", tags.genre)
        assertNull(tags.bpm)
        assertNull(tags.lyrics)
        assertEquals(0L, tags.durationMs)
        assertNull(tags.picture)
        assertNull(tags.pictureMime)
        assertNull(tags.replayGainDb)
    }

    private fun id3TxxxPayload(enc: Int, desc: String, value: String): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(enc)
        out.write(encodeId3String(enc, desc))
        out.write(terminatorFor(enc))
        out.write(encodeId3String(enc, value))
        return out.toByteArray()
    }

    private fun buildMp4Freeform(mean: String, name: String, value: String): ByteArray {
        val meanAtom = mp4Box("mean", ByteArray(4) + mean.toByteArray(Charsets.UTF_8))
        val nameAtom = mp4Box("name", ByteArray(4) + name.toByteArray(Charsets.UTF_8))
        val dataAtom = mp4Box("data", u32be(1) + u32be(0) + value.toByteArray(Charsets.UTF_8))
        return mp4Box("----", meanAtom + nameAtom + dataAtom)
    }

    private fun buildMp4Raw(timescale: Int, duration: Int, ilstChildren: List<ByteArray>): ByteArray {
        val ftyp = mp4Box("ftyp", "M4A ".toByteArray(Charsets.ISO_8859_1) + u32be(0))
        val mvhdBody = ByteArray(100)
        u32be(timescale).copyInto(mvhdBody, 12)
        u32be(duration).copyInto(mvhdBody, 16)
        val mvhd = mp4Box("mvhd", mvhdBody)
        val ilstBody = ByteArrayOutputStream().apply { ilstChildren.forEach { write(it) } }.toByteArray()
        val ilst = mp4Box("ilst", ilstBody)
        val meta = mp4Box("meta", ByteArray(4) + ilst)
        val udta = mp4Box("udta", meta)
        return ftyp + mp4Box("moov", mvhd + udta)
    }

    private data class FlacPic(val type: Int, val mime: String, val data: ByteArray)

    private data class Mp4Item(val fourcc: String, val dataType: Int, val payload: ByteArray)

    private fun buildFlac(
        sampleRate: Int,
        totalSamples: Long,
        comments: List<Pair<String, String>>,
        pictures: List<FlacPic>,
    ): ByteArray {
        val out = ByteArrayOutputStream()
        out.write("fLaC".toByteArray(Charsets.ISO_8859_1))

        val streamInfo = ByteArray(34)
        streamInfo[10] = ((sampleRate ushr 12) and 0xFF).toByte()
        streamInfo[11] = ((sampleRate ushr 4) and 0xFF).toByte()
        streamInfo[12] = ((sampleRate and 0x0F) shl 4).toByte()
        streamInfo[13] = ((totalSamples ushr 32) and 0x0F).toByte()
        streamInfo[14] = ((totalSamples ushr 24) and 0xFF).toByte()
        streamInfo[15] = ((totalSamples ushr 16) and 0xFF).toByte()
        streamInfo[16] = ((totalSamples ushr 8) and 0xFF).toByte()
        streamInfo[17] = (totalSamples and 0xFF).toByte()

        val vorbis = ByteArrayOutputStream().apply {
            val vendor = "midnight-test".toByteArray(Charsets.UTF_8)
            write(u32le(vendor.size))
            write(vendor)
            write(u32le(comments.size))
            for ((k, v) in comments) {
                val entry = "$k=$v".toByteArray(Charsets.UTF_8)
                write(u32le(entry.size))
                write(entry)
            }
        }.toByteArray()

        val blocks = mutableListOf<Pair<Int, ByteArray>>()
        blocks += 0 to streamInfo
        blocks += 4 to vorbis
        for (pic in pictures) {
            val picBytes = ByteArrayOutputStream().apply {
                val mime = pic.mime.toByteArray(Charsets.ISO_8859_1)
                val desc = ByteArray(0)
                write(u32be(pic.type))
                write(u32be(mime.size))
                write(mime)
                write(u32be(desc.size))
                write(u32be(500))
                write(u32be(500))
                write(u32be(24))
                write(u32be(0))
                write(u32be(pic.data.size))
                write(pic.data)
            }.toByteArray()
            blocks += 6 to picBytes
        }

        blocks.forEachIndexed { i, (type, payload) ->
            val last = i == blocks.lastIndex
            out.write(((if (last) 0x80 else 0) or (type and 0x7F)))
            out.write(u24be(payload.size))
            out.write(payload)
        }
        return out.toByteArray()
    }

    private fun buildId3(version: Int, frames: List<Pair<String, ByteArray>>): ByteArray {
        val body = ByteArrayOutputStream()
        for ((id, payload) in frames) {
            body.write(id.toByteArray(Charsets.ISO_8859_1))
            body.write(if (version == 3) u32be(payload.size) else syncsafe32(payload.size))
            body.write(byteArrayOf(0, 0))
            body.write(payload)
        }
        val bodyBytes = body.toByteArray()
        return ByteArrayOutputStream().apply {
            write("ID3".toByteArray(Charsets.ISO_8859_1))
            write(version)
            write(0)
            write(0)
            write(syncsafe32(bodyBytes.size))
            write(bodyBytes)
        }.toByteArray()
    }

    private fun id3TextPayload(enc: Int, text: String, littleEndian: Boolean = false): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(enc)
        out.write(encodeId3String(enc, text, littleEndian))
        return out.toByteArray()
    }

    private fun id3UsltPayload(enc: Int, lang: String, desc: String, lyrics: String): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(enc)
        out.write(lang.toByteArray(Charsets.ISO_8859_1))
        if (desc.isNotEmpty()) out.write(encodeId3String(enc, desc))
        out.write(terminatorFor(enc))
        out.write(encodeId3String(enc, lyrics))
        return out.toByteArray()
    }

    private fun id3ApicPayload(enc: Int, mime: String, picType: Int, desc: String, data: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(enc)
        out.write(mime.toByteArray(Charsets.ISO_8859_1))
        out.write(0)
        out.write(picType)
        if (desc.isNotEmpty()) out.write(encodeId3String(enc, desc))
        out.write(terminatorFor(enc))
        out.write(data)
        return out.toByteArray()
    }

    private fun encodeId3String(enc: Int, s: String, littleEndian: Boolean = false): ByteArray = when (enc) {
        1 -> if (littleEndian) {
            byteArrayOf(0xFF.toByte(), 0xFE.toByte()) + s.toByteArray(Charsets.UTF_16LE)
        } else {
            byteArrayOf(0xFE.toByte(), 0xFF.toByte()) + s.toByteArray(Charsets.UTF_16BE)
        }
        3 -> s.toByteArray(Charsets.UTF_8)
        else -> s.toByteArray(Charsets.ISO_8859_1)
    }

    private fun terminatorFor(enc: Int): ByteArray =
        if (enc == 1 || enc == 2) byteArrayOf(0, 0) else byteArrayOf(0)

    private fun buildMp4(timescale: Int, duration: Int, items: List<Mp4Item>): ByteArray {
        val ftyp = mp4Box("ftyp", "M4A ".toByteArray(Charsets.ISO_8859_1) + u32be(0))
        val mvhdBody = ByteArray(100)
        u32be(timescale).copyInto(mvhdBody, 12)
        u32be(duration).copyInto(mvhdBody, 16)
        val mvhd = mp4Box("mvhd", mvhdBody)

        val ilstBody = ByteArrayOutputStream()
        for (item in items) {
            val dataAtom = ByteArrayOutputStream().apply {
                write(u32be(16 + item.payload.size))
                write("data".toByteArray(Charsets.ISO_8859_1))
                write(u32be(item.dataType))
                write(u32be(0))
                write(item.payload)
            }.toByteArray()
            ilstBody.write(mp4Box(item.fourcc, dataAtom))
        }
        val ilst = mp4Box("ilst", ilstBody.toByteArray())
        val meta = mp4Box("meta", ByteArray(4) + ilst)
        val udta = mp4Box("udta", meta)
        val moov = mp4Box("moov", mvhd + udta)
        return ftyp + moov
    }

    private fun mp4Box(fourcc: String, payload: ByteArray): ByteArray =
        u32be(8 + payload.size) + fourcc.toByteArray(Charsets.ISO_8859_1) + payload

    private fun u16be(v: Int) = byteArrayOf(((v ushr 8) and 0xFF).toByte(), (v and 0xFF).toByte())

    private fun u24be(v: Int) = byteArrayOf(
        ((v ushr 16) and 0xFF).toByte(),
        ((v ushr 8) and 0xFF).toByte(),
        (v and 0xFF).toByte(),
    )

    private fun u32be(v: Int) = byteArrayOf(
        ((v ushr 24) and 0xFF).toByte(),
        ((v ushr 16) and 0xFF).toByte(),
        ((v ushr 8) and 0xFF).toByte(),
        (v and 0xFF).toByte(),
    )

    private fun u32le(v: Int) = byteArrayOf(
        (v and 0xFF).toByte(),
        ((v ushr 8) and 0xFF).toByte(),
        ((v ushr 16) and 0xFF).toByte(),
        ((v ushr 24) and 0xFF).toByte(),
    )

    private fun syncsafe32(v: Int) = byteArrayOf(
        ((v ushr 21) and 0x7F).toByte(),
        ((v ushr 14) and 0x7F).toByte(),
        ((v ushr 7) and 0x7F).toByte(),
        (v and 0x7F).toByte(),
    )
}
