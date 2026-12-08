package app.midnight.player.taste

data class LyricLine(val timeMs: Long, val text: String)

data class Lyrics(val lines: List<LyricLine>, val synced: Boolean) {
    /** Index of the line being sung at [positionMs], -1 before the first one. */
    fun indexAt(positionMs: Long): Int {
        if (!synced) return -1
        var lo = 0
        var hi = lines.size - 1
        var found = -1
        while (lo <= hi) {
            val mid = (lo + hi) / 2
            if (lines[mid].timeMs <= positionMs) {
                found = mid; lo = mid + 1
            } else hi = mid - 1
        }
        return found
    }

    val plainText: String get() = lines.joinToString("\n") { it.text }

    companion object {
        private val STAMP = Regex("""\[(\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?]""")
        private val OFFSET = Regex("""^\[offset:\s*([+-]?\d+)]""", RegexOption.IGNORE_CASE)
        private val META = Regex("""^\[[a-zA-Z]+:.*]$""")

        /** Synced when the text has LRC time stamps, plain otherwise. */
        fun parse(text: String): Lyrics {
            var offset = 0L
            val timed = mutableListOf<LyricLine>()
            val plain = mutableListOf<String>()
            for (raw in text.replace("\r\n", "\n").replace('\r', '\n').split('\n')) {
                val line = raw.trim()
                OFFSET.find(line)?.let { offset = it.groupValues[1].toLong(); return@let }
                val stamps = STAMP.findAll(line).toList()
                if (stamps.isNotEmpty() && line.startsWith("[")) {
                    val words = line.substring(stamps.last().range.last + 1).trim()
                    for (s in stamps) {
                        val min = s.groupValues[1].toLong()
                        val sec = s.groupValues[2].toLong()
                        val frac = s.groupValues[3]
                        val ms = when (frac.length) {
                            0 -> 0L
                            1 -> frac.toLong() * 100
                            2 -> frac.toLong() * 10
                            else -> frac.take(3).toLong()
                        }
                        timed += LyricLine(maxOf(0L, min * 60_000 + sec * 1000 + ms - offset), words)
                    }
                } else if (!META.matches(line)) {
                    plain += line
                }
            }
            if (timed.size >= 3) return Lyrics(timed.sortedBy { it.timeMs }, true)
            val lines = plain.dropWhile { it.isEmpty() }.dropLastWhile { it.isEmpty() }
            return Lyrics(lines.map { LyricLine(0, it) }, false)
        }
    }
}
