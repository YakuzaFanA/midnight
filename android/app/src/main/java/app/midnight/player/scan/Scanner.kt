package app.midnight.player.scan

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.provider.DocumentsContract
import app.midnight.player.data.Library
import app.midnight.player.data.Track
import app.midnight.player.taste.Lyrics
import app.midnight.player.taste.Moods
import java.io.File
import java.io.FileInputStream
import java.nio.ByteBuffer
import java.nio.channels.FileChannel

/** Walks a folder the user picked (Storage Access Framework) and reads each music file's tags and embedded art. */
class Scanner(private val context: Context, private val coverDir: File, private val lyricsDir: File) {
    companion object {
        val AUDIO_EXT = setOf("flac", "mp3", "m4a", "mp4", "aac", "alac", "ogg", "oga", "opus", "wav")
        private const val COVER_PX = 640

        fun folderName(context: Context, tree: Uri): String = try {
            val docId = DocumentsContract.getTreeDocumentId(tree)
            val doc = DocumentsContract.buildDocumentUriUsingTree(tree, docId)
            context.contentResolver.query(doc, arrayOf(DocumentsContract.Document.COLUMN_DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            } ?: docId.substringAfterLast(':').ifEmpty { docId }
        } catch (e: Exception) {
            tree.lastPathSegment.orEmpty()
        }

        /** Saves cover art as a JPEG at most 640 px wide, named by its content so an album's songs share one file. */
        fun saveCover(dir: File, bytes: ByteArray): String? {
            val md5 = java.security.MessageDigest.getInstance("MD5").digest(bytes).joinToString("") { "%02x".format(it) }
            val file = File(dir, "$md5.jpg")
            if (file.isFile) return file.path
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
            if (bounds.outWidth <= 0) return null
            var sample = 1
            while (bounds.outWidth / (sample * 2) >= COVER_PX) sample *= 2
            val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, BitmapFactory.Options().apply { inSampleSize = sample }) ?: return null
            val scaled = if (bmp.width > COVER_PX) Bitmap.createScaledBitmap(bmp, COVER_PX, bmp.height * COVER_PX / bmp.width, true) else bmp
            val tmp = File(dir, file.name + ".tmp")
            tmp.outputStream().use { scaled.compress(Bitmap.CompressFormat.JPEG, 88, it) }
            tmp.renameTo(file)
            return file.path
        }
    }

    private class ChannelSource(private val ch: FileChannel) : ByteSource {
        override val size: Long = ch.size()
        override fun read(pos: Long, buf: ByteArray, off: Int, len: Int): Int = ch.read(ByteBuffer.wrap(buf, off, len), pos).coerceAtLeast(0)
    }

    /** Calls [onTrack] for each song under [tree]; songs unchanged since [known] keep what was found before. */
    fun scan(tree: Uri, known: Map<String, Track>, onTrack: (Track) -> Unit): Boolean {
        val rootId = try { DocumentsContract.getTreeDocumentId(tree) } catch (e: Exception) { return false }
        val stack = ArrayDeque(listOf(rootId))
        var opened = false
        val cols = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_LAST_MODIFIED,
            DocumentsContract.Document.COLUMN_SIZE,
        )
        while (stack.isNotEmpty()) {
            val parent = stack.removeLast()
            val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent)
            val cursor = try { context.contentResolver.query(children, cols, null, null, null) } catch (e: Exception) { null } ?: continue
            opened = true
            cursor.use { c ->
                while (c.moveToNext()) {
                    val id = c.getString(0) ?: continue
                    val name = c.getString(1) ?: ""
                    val mime = c.getString(2) ?: ""
                    if (mime == DocumentsContract.Document.MIME_TYPE_DIR) {
                        if (!name.startsWith(".")) stack.addLast(id)
                        continue
                    }
                    if (name.substringAfterLast('.', "").lowercase() !in AUDIO_EXT) continue
                    val modified = c.getLong(3)
                    val size = c.getLong(4)
                    val uri = DocumentsContract.buildDocumentUriUsingTree(tree, id).toString()
                    val old = known[uri]
                    if (old != null && old.modified == modified && old.size == size) {
                        onTrack(old); continue
                    }
                    read(Uri.parse(uri), name, tree.toString(), modified, size, old)?.let(onTrack)
                }
            }
        }
        return opened
    }

    private fun read(uri: Uri, fileName: String, folder: String, modified: Long, size: Long, old: Track?): Track? {
        var tags = try {
            context.contentResolver.openFileDescriptor(uri, "r")?.use { pfd ->
                FileInputStream(pfd.fileDescriptor).channel.use { TagReader.read(ChannelSource(it)) }
            } ?: Tags()
        } catch (e: Exception) { Tags() }

        // Android's own reader fills what the tag reader could not (length of MP3s, tags of OGG/WAV files)
        if (tags.durationMs <= 0 || tags.title.isEmpty() || tags.artist.isEmpty() || tags.picture == null) {
            val r = MediaMetadataRetriever()
            try {
                r.setDataSource(context, uri)
                fun m(k: Int) = r.extractMetadata(k)?.trim().orEmpty()
                tags = tags.copy(
                    durationMs = tags.durationMs.takeIf { it > 0 } ?: m(MediaMetadataRetriever.METADATA_KEY_DURATION).toLongOrNull() ?: 0,
                    title = tags.title.ifEmpty { m(MediaMetadataRetriever.METADATA_KEY_TITLE) },
                    artist = tags.artist.ifEmpty { m(MediaMetadataRetriever.METADATA_KEY_ARTIST).ifEmpty { m(MediaMetadataRetriever.METADATA_KEY_ALBUMARTIST) } },
                    album = tags.album.ifEmpty { m(MediaMetadataRetriever.METADATA_KEY_ALBUM) },
                    genre = tags.genre.ifEmpty { m(MediaMetadataRetriever.METADATA_KEY_GENRE) },
                    picture = tags.picture ?: r.embeddedPicture,
                )
            } catch (e: Exception) {
            } finally {
                try { r.release() } catch (e: Exception) { }
            }
        }
        if (tags.durationMs in 1 until 1000) return null

        val cover = tags.picture?.let { try { saveCover(coverDir, it) } catch (e: Exception) { null } } ?: old?.cover
        var lyricsPath = old?.lyrics
        var feeling = old?.feeling
        tags.lyrics?.let { text ->
            val f = File(lyricsDir, Library.hash(uri.toString()) + ".lrc")
            f.writeText(text)
            lyricsPath = f.path
            feeling = Moods.lyricFeeling(Lyrics.parse(text).plainText) ?: feeling
        }
        return Track(
            id = uri.toString(),
            title = tags.title.ifEmpty { fileName.substringBeforeLast('.') },
            artist = tags.artist,
            album = tags.album,
            genre = tags.genre,
            durationMs = tags.durationMs,
            bpm = tags.bpm,
            cover = cover,
            lyrics = lyricsPath,
            feeling = feeling,
            folder = folder,
            modified = modified,
            size = size,
            replayGainDb = tags.replayGainDb,
        )
    }
}
