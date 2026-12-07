package dev.thorraider.tr123

import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.InputStream
import java.io.OutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.Inflater
import java.util.zip.ZipFile

/**
 * Drop-in install of the Gold Edition mod (Nexus mod 945) into the game folder.
 *
 * Accepts the mod as a folder or a .zip, in either of its two packages:
 *  - "No Installer": the game layout itself (tomb123.exe, 1/, 2/, 3/ ...), possibly under a wrapper folder;
 *  - "Official Installer": FILES/FILES.msi plus FILES1..n.cab. The MSI's tables give every file's place in the
 *    game folder; the cabinets (MSZIP, spanning several volumes) are unpacked straight into it.
 *
 * Every game file that gets replaced is first moved to [BACKUP] inside the game folder and listed in its
 * manifest, together with every file that was added, so [remove] puts the game back exactly as it was.
 */
object GoldEdition {
    const val BACKUP = ".thor-gold-backup"
    private const val MANIFEST = "manifest.txt"

    class Progress(val done: Long, val total: Long, val file: String)

    fun installed(installDir: String) = File(File(installDir, BACKUP), MANIFEST).isFile

    /** Installs from [source] (folder or .zip). Returns null on success, else a message. */
    fun install(source: File, installDir: String, onProgress: (Progress) -> Unit): String? = runCatching {
        val game = File(installDir)
        if (!File(game, "tomb123.exe").isFile) return "The game folder has no tomb123.exe."
        Installer(game, onProgress).use { inst ->
            val pkg = Package.open(source) ?: return "No Gold Edition files found in ${source.name}."
            pkg.use { it.copyInto(inst) }
            if (inst.count == 0) return "No game files found in ${source.name}."
        }
        null
    }.getOrElse { "Install failed: ${it.message ?: it.javaClass.simpleName}" }

    /** Restores the original game files and deletes the added ones. Returns null on success, else a message. */
    fun remove(installDir: String): String? = runCatching {
        val game = File(installDir)
        val backup = File(game, BACKUP)
        val manifest = File(backup, MANIFEST)
        if (!manifest.isFile) return "Gold Edition is not installed."
        var missing = 0
        // Undo in reverse order (a path listed twice would otherwise lose its original).
        for (line in manifest.readLines().asReversed()) {
            if (line.length < 3) continue
            val rel = line.substring(2)
            val dest = safeFile(game, rel) ?: continue
            when (line[0]) {
                'A' -> dest.delete()
                'R' -> {
                    val orig = File(backup, rel)
                    if (orig.isFile) {
                        dest.delete()
                        if (!orig.renameTo(dest)) orig.copyTo(dest, overwrite = true).also { orig.delete() }
                    } else missing++
                }
            }
        }
        backup.deleteRecursively()
        if (missing > 0) "Gold Edition removed, but $missing original files were missing from the backup. Verify the game files with the Steam download." else null
    }.getOrElse { "Remove failed: ${it.message ?: it.javaClass.simpleName}" }

    /** Only the game's own places are written: tomb123.exe and the 1, 2, 3 folders. */
    internal fun gamePath(rel: String): String? {
        val r = rel.replace('\\', '/').trimStart('/')
        if (r.isEmpty() || r.endsWith("/") || r.split('/').any { it == ".." || it == "." || it.isEmpty() }) return null
        return if (r.equals("tomb123.exe", true) || (r.length > 2 && r[0] in "123" && r[1] == '/')) r else null
    }

    private fun safeFile(game: File, rel: String): File? {
        val f = File(game, rel)
        return if (f.canonicalPath.startsWith(game.canonicalPath + File.separator)) f else null
    }

    /** Writes files into the game folder, moving each original into the backup first. */
    private class Installer(val game: File, val onProgress: (Progress) -> Unit) : AutoCloseable {
        val backup = File(game, BACKUP).apply { mkdirs() }
        private val manifestFile = File(backup, MANIFEST)
        private val known = HashSet<String>().apply {
            if (manifestFile.isFile) manifestFile.forEachLine { if (it.length > 2) add(it.substring(2).lowercase()) }
        }
        private val manifest = FileOutputStream(manifestFile, true).bufferedWriter()
        var total = 0L
        var done = 0L
        var count = 0
        private var lastReport = 0L

        /** Existing file with the same name in any letter case (the game folder may differ from the package). */
        private fun existing(rel: String): File? {
            var dir = game
            val parts = rel.split('/')
            for ((i, p) in parts.withIndex()) {
                val exact = File(dir, p)
                val hit = if (exact.exists()) exact else dir.listFiles()?.firstOrNull { it.name.equals(p, true) } ?: return null
                if (i == parts.lastIndex) return hit
                dir = hit
            }
            return null
        }

        /** Returns the stream to write [rel] to, or null to skip it. Close it to commit the file. */
        fun open(relRaw: String, track: Boolean = true): OutputStream? {
            val rel0 = gamePath(relRaw) ?: return null
            val hit = existing(rel0)
            // Keep the letter case already used in the game folder.
            val rel = if (hit != null) hit.relativeTo(game).path.replace(File.separatorChar, '/') else rel0
            val dest = safeFile(game, rel) ?: return null
            dest.parentFile?.mkdirs()
            val tmp = File(dest.path + ".thor-tmp")
            val out = FileOutputStream(tmp)
            return object : OutputStream() {
                val buf = out.buffered(1 shl 16)
                override fun write(b: Int) = buf.write(b).also { if (track) add(1) }
                override fun write(b: ByteArray, off: Int, len: Int) = buf.write(b, off, len).also { if (track) add(len.toLong()) }
                override fun close() {
                    buf.close()
                    commit(rel, dest, tmp)
                }
            }
        }

        private fun commit(rel: String, dest: File, tmp: File) {
            val key = rel.lowercase()
            if (key !in known) {
                if (dest.exists()) {
                    val orig = File(backup, rel)
                    orig.parentFile?.mkdirs()
                    manifest.write("R $rel\n")
                    manifest.flush()
                    if (!dest.renameTo(orig)) error("could not back up $rel")
                } else {
                    manifest.write("A $rel\n")
                    manifest.flush()
                }
                known.add(key)
            } else dest.delete()
            if (!tmp.renameTo(dest)) error("could not write $rel")
            count++
            report(rel, force = true)
        }

        fun add(n: Long) {
            done += n
            report("", force = false)
        }

        private var current = ""
        private fun report(file: String, force: Boolean) {
            if (file.isNotEmpty()) current = file
            val now = System.nanoTime()
            if (force && now - lastReport < 100_000_000L) return
            if (!force && now - lastReport < 250_000_000L) return
            lastReport = now
            onProgress(Progress(done, total, current))
        }

        override fun close() {
            manifest.close()
            onProgress(Progress(total, total, ""))
        }
    }

    /** A mod package: a folder or zip, in plain game layout or as the official installer (MSI + cabinets). */
    private abstract class Package : AutoCloseable {
        abstract fun copyInto(inst: Installer)

        companion object {
            fun open(src: File): Package? {
                if (src.isDirectory) {
                    val all = src.walkTopDown().filter { it.isFile }.map { it.relativeTo(src).path.replace(File.separatorChar, '/') }.toList()
                    val tree = FileTree(src, all)
                    return InstallerPackage.find(tree) ?: PlainPackage.find(tree)
                }
                if (!src.name.lowercase().endsWith(".zip")) return null
                val tree = ZipTree(ZipFile(src))
                return InstallerPackage.find(tree) ?: PlainPackage.find(tree) ?: run { tree.close(); null }
            }
        }
    }

    /** Files of a folder or zip by relative path. */
    private interface Tree : AutoCloseable {
        val paths: List<String>
        fun size(path: String): Long
        fun open(path: String): InputStream
    }

    private class FileTree(val root: File, override val paths: List<String>) : Tree {
        override fun size(path: String) = File(root, path).length()
        override fun open(path: String): InputStream = FileInputStream(File(root, path))
        override fun close() {}
    }

    private class ZipTree(val zip: ZipFile) : Tree {
        private val entries = zip.entries().asSequence().filter { !it.isDirectory }.associateBy { it.name.replace('\\', '/') }
        override val paths = entries.keys.toList()
        override fun size(path: String) = entries[path]?.size?.takeIf { it >= 0 } ?: 0L
        override fun open(path: String): InputStream = zip.getInputStream(entries.getValue(path))
        override fun close() = zip.close()
    }

    /** The game layout itself, possibly inside wrapper folders: copied file by file. */
    private class PlainPackage(val tree: Tree, val prefix: String) : Package() {
        companion object {
            // The layout may sit inside wrapper folders ("Gold/1/TEX/..."): the prefix is what comes before a game folder.
            private val layout = Regex("^(.*/)?[123]/(tex/|data/|item/|fmv/|pix/|sfx/|tracks/|text/|tomb[123]\\.dll$)", RegexOption.IGNORE_CASE)

            fun find(tree: Tree): PlainPackage? {
                val prefix = tree.paths.mapNotNull { layout.find(it)?.groupValues?.get(1) }.minByOrNull { it.length } ?: return null
                return PlainPackage(tree, prefix)
            }
        }

        override fun copyInto(inst: Installer) {
            val files = tree.paths.filter { it.startsWith(prefix) && gamePath(it.removePrefix(prefix)) != null }
            inst.total = files.sumOf { tree.size(it) }
            for (p in files) {
                val out = inst.open(p.removePrefix(prefix)) ?: continue
                tree.open(p).use { input -> out.use { input.copyTo(it, 1 shl 16) } }
            }
        }

        override fun close() = tree.close()
    }

    /** The official installer: FILES.msi names every file; the cabinets hold them. */
    private class InstallerPackage(val tree: Tree, val msiPath: String) : Package() {
        companion object {
            fun find(tree: Tree): InstallerPackage? {
                val msi = tree.paths.firstOrNull { it.substringAfterLast('/').equals("FILES.msi", true) }
                    ?: tree.paths.filter { it.lowercase().endsWith(".msi") }.singleOrNull() ?: return null
                return InstallerPackage(tree, msi)
            }
        }

        override fun copyInto(inst: Installer) {
            val msiBytes = tree.open(msiPath).use { it.readBytes() }
            val db = Msi(Cfb(msiBytes))
            val places = db.filePlaces()
            val cabs = db.cabinets()
            if (places.isEmpty() || cabs.isEmpty()) error("the installer lists no files")
            val dir = msiPath.substringBeforeLast('/', "").let { if (it.isEmpty()) "" else "$it/" }
            fun cabPath(name: String) = tree.paths.firstOrNull { it.equals(dir + name, true) }
                ?: tree.paths.firstOrNull { it.substringAfterLast('/').equals(name, true) } ?: error("$name is missing")
            inst.total = cabs.sumOf { tree.size(cabPath(it)) }
            // Progress counts the compressed cabinet bytes read; file writes do not add to it.
            CabSet(
                open = { name ->
                    val raw = tree.open(cabPath(name))
                    object : InputStream() {
                        override fun read(): Int = raw.read().also { if (it >= 0) inst.add(1) }
                        override fun read(b: ByteArray, off: Int, len: Int): Int = raw.read(b, off, len).also { if (it > 0) inst.add(it.toLong()) }
                        override fun close() = raw.close()
                    }
                },
                sink = { key -> places[key]?.let { rel -> inst.open(rel, track = false) } },
            ).run(cabs.first())
        }

        override fun close() = tree.close()
    }

    // ---------------------------------------------------------------------------------------------------------
    // Compound File Binary (the container format of .msi files).

    class Cfb(private val data: ByteArray) {
        private val b = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN)
        private val sectorSize = 1 shl b.getShort(0x1e).toInt()
        private val miniSize = 1 shl b.getShort(0x20).toInt()
        private val miniCutoff = b.getInt(0x38).toLong() and 0xffffffffL
        private val fat: IntArray
        private val miniFat: IntArray
        private val miniStream: ByteArray
        val streams = HashMap<String, ByteArray>()

        init {
            require(b.getLong(0) == 0xE11AB1A1E011CFD0uL.toLong()) { "not an MSI file" }
            val fatSectors = ArrayList<Int>()
            for (i in 0 until 109) b.getInt(0x4c + i * 4).let { if (it >= 0) fatSectors.add(it) }
            var difat = b.getInt(0x44)
            var nDifat = b.getInt(0x48)
            while (difat >= 0 && nDifat-- > 0) {
                val off = sectorOffset(difat)
                for (i in 0 until sectorSize / 4 - 1) b.getInt(off + i * 4).let { if (it >= 0) fatSectors.add(it) }
                difat = b.getInt(off + sectorSize - 4)
            }
            val n = b.getInt(0x2c).coerceAtMost(fatSectors.size)
            fat = IntArray(n * sectorSize / 4)
            for (s in 0 until n) for (i in 0 until sectorSize / 4) fat[s * sectorSize / 4 + i] = b.getInt(sectorOffset(fatSectors[s]) + i * 4)
            val miniFatBytes = chain(b.getInt(0x3c), -1)
            miniFat = IntArray(miniFatBytes.size / 4) { ByteBuffer.wrap(miniFatBytes, it * 4, 4).order(ByteOrder.LITTLE_ENDIAN).int }
            val dir = chain(b.getInt(0x30), -1)
            val d = ByteBuffer.wrap(dir).order(ByteOrder.LITTLE_ENDIAN)
            var root = ByteArray(0)
            val pendingMini = HashMap<String, Pair<Int, Long>>()
            for (e in 0 until dir.size / 128) {
                val o = e * 128
                val type = dir[o + 0x42].toInt()
                val nameLen = (d.getShort(o + 0x40).toInt() and 0xffff) / 2 - 1
                if (nameLen < 0 || nameLen > 31) continue
                val name = CharArray(nameLen) { d.getChar(o + it * 2) }
                val start = d.getInt(o + 0x74)
                val size = d.getInt(o + 0x78).toLong() and 0xffffffffL
                // Small streams live in the mini stream (the root entry's data), read once that is known.
                if (type == 5) root = chain(start, size)
                else if (type == 2 && size < miniCutoff) pendingMini[decodeName(String(name))] = start to size
                else if (type == 2) streams[decodeName(String(name))] = chain(start, size)
            }
            miniStream = root
            for ((k, v) in pendingMini) streams[k] = miniChain(v.first, v.second)
        }

        private fun sectorOffset(s: Int) = (s + 1) * sectorSize

        private fun chain(start: Int, size: Long): ByteArray {
            val out = ByteArrayOutputStream()
            var s = start
            var guard = 0
            while (s >= 0 && guard++ < 10_000_000) {
                val off = sectorOffset(s)
                if (off + sectorSize > data.size) break
                out.write(data, off, sectorSize)
                if (size >= 0 && out.size() >= size) break
                s = if (s < fat.size) fat[s] else -2
            }
            val bytes = out.toByteArray()
            return if (size >= 0 && bytes.size > size) bytes.copyOf(size.toInt()) else bytes
        }

        private fun miniChain(start: Int, size: Long): ByteArray {
            val out = ByteArrayOutputStream()
            var s = start
            while (s >= 0 && out.size() < size) {
                val off = s * miniSize
                if (off + miniSize > miniStream.size) break
                out.write(miniStream, off, miniSize)
                s = if (s < miniFat.size) miniFat[s] else -2
            }
            return out.toByteArray().copyOf(size.toInt())
        }

        companion object {
            // MSI packs stream names into CJK code points (two base64-like characters per code point);
            // 0x4840 marks a table stream, written here as a leading '!'.
            fun decodeName(s: String): String {
                fun mime(x: Int) = when (x) {
                    in 0..9 -> '0' + x
                    in 10..35 -> 'A' + (x - 10)
                    in 36..61 -> 'a' + (x - 36)
                    62 -> '.'
                    else -> '_'
                }
                val sb = StringBuilder()
                for (c in s) {
                    val v = c.code
                    when {
                        v in 0x3800 until 0x4800 -> { sb.append(mime((v - 0x3800) and 0x3f)); sb.append(mime(((v - 0x3800) shr 6) and 0x3f)) }
                        v in 0x4800 until 0x4840 -> sb.append(mime(v - 0x4800))
                        v == 0x4840 -> sb.append('!')
                        else -> sb.append(c)
                    }
                }
                return sb.toString()
            }
        }
    }

    // ---------------------------------------------------------------------------------------------------------
    // MSI database: the few tables needed to place files.

    class Msi(private val cfb: Cfb) {
        private val strings = ArrayList<String>()
        private var refSize = 2

        init {
            val pool = cfb.streams["!_StringPool"] ?: error("no string pool")
            val sdata = cfb.streams["!_StringData"] ?: ByteArray(0)
            val p = ByteBuffer.wrap(pool).order(ByteOrder.LITTLE_ENDIAN)
            val count = pool.size / 4
            if ((p.getShort(2).toInt() and 0x8000) != 0) refSize = 3
            strings.add("")
            var i = 1
            var offset = 0
            fun u16(k: Int) = p.getShort(k * 2).toInt() and 0xffff
            while (i < count) {
                val refs = u16(i * 2 + 1)
                if (u16(i * 2) == 0 && refs == 0) { strings.add(""); i++; continue }
                val len: Int
                if (u16(i * 2) == 0) {
                    len = (u16(i * 2 + 3) shl 16) + u16(i * 2 + 2)
                    i += 2
                } else {
                    len = u16(i * 2)
                    i += 1
                }
                val end = (offset + len).coerceAtMost(sdata.size)
                strings.add(String(sdata, offset, end - offset, Charsets.UTF_8))
                offset += len
            }
        }

        private class Column(val name: String, val number: Int, val type: Int)

        private fun columns(table: String): List<Column> {
            val raw = cfb.streams["!_Columns"] ?: return emptyList()
            val rowSize = refSize * 2 + 4
            val rows = raw.size / rowSize
            val b = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)
            fun str(col: Int, r: Int): String {
                val o = col + r * refSize
                var id = b.getShort(o).toInt() and 0xffff
                if (refSize == 3) id = id or ((raw[o + 2].toInt() and 0xff) shl 16)
                return strings.getOrElse(id) { "" }
            }
            fun i16(col: Int, r: Int) = (b.getShort(col + r * 2).toInt() and 0xffff) xor 0x8000
            val cTable = 0
            val cNumber = rows * refSize
            val cName = cNumber + rows * 2
            val cType = cName + rows * refSize
            return (0 until rows).filter { str(cTable, it) == table }.map { Column(str(cName, it), i16(cNumber, it), i16(cType, it)) }.sortedBy { it.number }
        }

        /** Rows of [table] as maps column name -> value (strings as text, integers as decimal text). */
        fun table(table: String): List<Map<String, String>> {
            val cols = columns(table)
            val raw = cfb.streams["!$table"] ?: return emptyList()
            if (cols.isEmpty()) return emptyList()
            fun width(t: Int) = when {
                (t and 0x1000.inv()) == 0x0900 -> 2 // binary: a stream reference
                (t and 0x0800) != 0 -> refSize
                (t and 0xff) <= 2 -> 2
                else -> 4
            }
            val widths = cols.map { width(it.type) }
            val rowSize = widths.sum()
            if (rowSize == 0) return emptyList()
            val rows = raw.size / rowSize
            val b = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)
            val out = ArrayList<Map<String, String>>(rows)
            for (r in 0 until rows) {
                val m = HashMap<String, String>()
                var colStart = 0
                for ((ci, c) in cols.withIndex()) {
                    val w = widths[ci]
                    val o = colStart + r * w
                    m[c.name] = if ((c.type and 0x0800) != 0) {
                        var id = b.getShort(o).toInt() and 0xffff
                        if (w == 3) id = id or ((raw[o + 2].toInt() and 0xff) shl 16)
                        strings.getOrElse(id) { "" }
                    } else if (w == 2) {
                        val v = b.getShort(o).toInt() and 0xffff
                        if (v == 0) "" else ((v xor 0x8000).toShort()).toString()
                    } else {
                        val v = b.getInt(o)
                        if (v == 0) "" else (v xor Int.MIN_VALUE).toString()
                    }
                    colStart += rows * w
                }
                out.add(m)
            }
            return out
        }

        /** File key (as stored in the cabinets) -> path relative to the install folder. */
        fun filePlaces(): Map<String, String> {
            val dirs = table("Directory").associate { it["Directory"]!! to (it["Directory_Parent"].orEmpty() to it["DefaultDir"].orEmpty()) }
            val root = if ("APPDIR" in dirs) "APPDIR" else dirs.entries.firstOrNull { it.value.first == "TARGETDIR" }?.key
            fun longName(s: String) = s.substringBefore(':').substringAfterLast('|')
            val memo = HashMap<String, String?>()
            fun path(d: String, depth: Int = 0): String? = memo.getOrPut(d) {
                if (d == root) return@getOrPut ""
                val (parent, def) = dirs[d] ?: return@getOrPut null
                if (parent.isEmpty() || depth > 64) return@getOrPut null
                val pp = path(parent, depth + 1) ?: return@getOrPut null
                val n = longName(def)
                if (n == "." || n.isEmpty()) pp else if (pp.isEmpty()) n else "$pp/$n"
            }
            val comps = table("Component").associate { it["Component"]!! to it["Directory_"].orEmpty() }
            val out = HashMap<String, String>()
            for (f in table("File")) {
                val key = f["File"] ?: continue
                val dir = path(comps[f["Component_"]] ?: continue) ?: continue
                val name = longName(f["FileName"] ?: continue)
                out[key] = if (dir.isEmpty()) name else "$dir/$name"
            }
            return out
        }

        /** Cabinet file names in disk order. */
        fun cabinets(): List<String> = table("Media").sortedBy { it["DiskId"]?.toIntOrNull() ?: 0 }.mapNotNull { it["Cabinet"]?.takeIf { c -> c.isNotEmpty() && !c.startsWith("#") } }
    }

    // ---------------------------------------------------------------------------------------------------------
    // Cabinet set reader: follows the volume chain, handles folders and data blocks spanning volumes,
    // MSZIP (deflate blocks sharing a 32 KB history) and stored data.

    class CabSet(val open: (String) -> InputStream, val sink: (String) -> OutputStream?) {
        private class CabFile(val name: String, val size: Long, val offset: Long, val folder: Int)

        private class Folder(val type: Int) {
            val files = ArrayList<CabFile>()
            val window = ByteArray(32768)
            var windowLen = 0
            var pos = 0L
            var index = 0
            var out: OutputStream? = null
            var outEnd = 0L
            val inflater = Inflater(true)

            fun add(f: CabFile) {
                files.add(f)
                files.sortBy { it.offset }
            }

            fun write(sink: (String) -> OutputStream?, data: ByteArray, len: Int) {
                var off = 0
                while (off < len) {
                    if (out != null && pos >= outEnd) { out!!.close(); out = null }
                    if (out == null) {
                        while (index < files.size && files[index].offset + files[index].size <= pos) {
                            // Zero-length or already passed (should not happen): still create empty files.
                            val f = files[index++]
                            if (f.size == 0L) sink(f.name)?.close()
                        }
                        if (index < files.size && files[index].offset <= pos) {
                            val f = files[index++]
                            out = sink(f.name) ?: NullOut
                            outEnd = f.offset + f.size
                        }
                    }
                    val stop = when {
                        out != null -> outEnd
                        index < files.size -> files[index].offset
                        else -> Long.MAX_VALUE
                    }
                    val n = minOf((len - off).toLong(), stop - pos).toInt().coerceAtLeast(0)
                    if (n == 0 && out == null) break // cannot happen: guards against looping forever
                    out?.write(data, off, n)
                    off += n
                    pos += n
                }
                if (out != null && pos >= outEnd) { out!!.close(); out = null }
            }

            fun finish(sink: (String) -> OutputStream?) {
                out?.close()
                out = null
                while (index < files.size) { val f = files[index++]; if (f.size == 0L) sink(f.name)?.close() }
                inflater.end()
            }
        }

        private object NullOut : OutputStream() {
            override fun write(b: Int) {}
            override fun write(b: ByteArray, off: Int, len: Int) {}
        }

        private class Le(input: InputStream) {
            val s = BufferedInputStream(input, 1 shl 16)
            var pos = 0L
            fun u8(): Int = s.read().also { if (it < 0) throw EOFException(); pos++ }
            fun u16(): Int = u8() or (u8() shl 8)
            fun u32(): Long = (u16().toLong() or (u16().toLong() shl 16))
            fun bytes(n: Int): ByteArray {
                val b = ByteArray(n)
                var o = 0
                while (o < n) { val r = s.read(b, o, n - o); if (r < 0) throw EOFException(); o += r }
                pos += n
                return b
            }
            fun skipTo(p: Long) {
                require(p >= pos) { "cabinet out of order" }
                var left = p - pos
                while (left > 0) { val k = s.skip(left); if (k <= 0) { u8(); left-- } else left -= k }
                pos = p
            }
            fun cstr(): String {
                val bo = ByteArrayOutputStream()
                while (true) { val c = u8(); if (c == 0) break; bo.write(c) }
                return bo.toString("UTF-8")
            }
        }

        fun run(first: String) {
            var name: String? = first
            var carry: Folder? = null
            var partial: ByteArray? = null
            val out = ByteArray(32768 + 64)
            while (name != null) {
                open(name).use { raw ->
                    val r = Le(raw)
                    require(r.u32() == 0x4643534DL) { "$name is not a cabinet" }
                    r.u32(); r.u32(); r.u32()
                    val coffFiles = r.u32()
                    r.u32(); r.u8(); r.u8()
                    val nFolders = r.u16()
                    val nFiles = r.u16()
                    val flags = r.u16()
                    r.u16(); r.u16()
                    var folderReserve = 0
                    var dataReserve = 0
                    if (flags and 4 != 0) {
                        val headerReserve = r.u16()
                        folderReserve = r.u8()
                        dataReserve = r.u8()
                        r.bytes(headerReserve)
                    }
                    if (flags and 1 != 0) { r.cstr(); r.cstr() }
                    var next: String? = null
                    if (flags and 2 != 0) { next = r.cstr(); r.cstr() }
                    val starts = LongArray(nFolders)
                    val blocks = IntArray(nFolders)
                    val types = IntArray(nFolders)
                    for (i in 0 until nFolders) {
                        starts[i] = r.u32()
                        blocks[i] = r.u16()
                        types[i] = r.u16()
                        r.bytes(folderReserve)
                    }
                    r.skipTo(coffFiles)
                    val files = ArrayList<CabFile>()
                    for (i in 0 until nFiles) {
                        val size = r.u32()
                        val off = r.u32()
                        val folder = r.u16()
                        r.u16(); r.u16(); r.u16()
                        files.add(CabFile(r.cstr(), size, off, folder))
                    }
                    for (fi in 0 until nFolders) {
                        val continuing = fi == 0 && carry != null && (flags and 1) != 0
                        val folder = if (continuing) carry!! else Folder(types[fi] and 0xf)
                        if (!continuing) carry?.finish(sink).also { carry = null }
                        val last = fi == nFolders - 1
                        for (f in files) {
                            val belongs = when (f.folder) {
                                0xFFFD, 0xFFFF -> false // continued from the previous volume: already known
                                0xFFFE -> last
                                else -> f.folder == fi
                            }
                            if (belongs) folder.add(f)
                        }
                        r.skipTo(starts[fi])
                        for (k in 0 until blocks[fi]) {
                            r.u32()
                            val cb = r.u16()
                            val uncomp = r.u16()
                            r.bytes(dataReserve)
                            var data = r.bytes(cb)
                            if (k == 0 && continuing && partial != null) { data = partial!! + data; partial = null }
                            if (uncomp == 0) { partial = data; continue } // block continues in the next volume
                            val n = decode(folder, data, uncomp, out)
                            folder.write(sink, out, n)
                        }
                        if (last && next != null) carry = folder else folder.finish(sink)
                    }
                    name = next
                }
            }
            carry?.finish(sink)
        }

        private fun decode(f: Folder, data: ByteArray, uncomp: Int, out: ByteArray): Int {
            when (f.type) {
                0 -> System.arraycopy(data, 0, out, 0, minOf(uncomp, data.size))
                1 -> {
                    require(data.size >= 2 && data[0] == 'C'.code.toByte() && data[1] == 'K'.code.toByte()) { "bad MSZIP block" }
                    val inf = f.inflater
                    inf.reset()
                    if (f.windowLen > 0) inf.setDictionary(f.window, 0, f.windowLen)
                    inf.setInput(data, 2, data.size - 2)
                    var n = 0
                    while (n < uncomp) {
                        val k = inf.inflate(out, n, uncomp - n)
                        if (k == 0) {
                            if (inf.needsDictionary()) error("MSZIP dictionary")
                            if (inf.finished() || inf.needsInput()) break
                        }
                        n += k
                    }
                    require(n == uncomp) { "MSZIP block short ($n of $uncomp)" }
                }
                else -> error("unsupported cabinet compression ${f.type} (only MSZIP)")
            }
            // History for the next block: the last 32 KB of output.
            if (uncomp >= 32768) {
                System.arraycopy(out, uncomp - 32768, f.window, 0, 32768)
                f.windowLen = 32768
            } else {
                val keep = minOf(32768 - uncomp, f.windowLen)
                System.arraycopy(f.window, f.windowLen - keep, f.window, 0, keep)
                System.arraycopy(out, 0, f.window, keep, uncomp)
                f.windowLen = keep + uncomp
            }
            return uncomp
        }
    }
}
