package dev.thorraider.tr123

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.security.MessageDigest

class GoldEditionTest {
    @Test
    fun gamePathsAreLimitedToTheGameFolders() {
        assertEquals("tomb123.exe", GoldEdition.gamePath("tomb123.exe"))
        assertEquals("1/TEX/A.DDS", GoldEdition.gamePath("1\\TEX\\A.DDS"))
        assertNull(GoldEdition.gamePath("FAQ.pdf"))
        assertNull(GoldEdition.gamePath("1/../../x"))
        assertNull(GoldEdition.gamePath("4/x"))
    }

    /**
     * Full install and remove from a real package. Set GOLD_PACKAGE to the zip or folder and GOLD_GAME to a
     * scratch copy of the game folder; GOLD_EXPECT may point at a folder with the expected result to compare.
     */
    @Test
    fun installAndRemoveRealPackage() {
        val pkg = System.getenv("GOLD_PACKAGE")
        val game = System.getenv("GOLD_GAME")
        assumeTrue(pkg != null && game != null)
        fun sha(f: File) = MessageDigest.getInstance("SHA-256").digest(f.readBytes()).joinToString("") { "%02x".format(it) }
        val before = sha(File(game, "1/tomb1.dll"))
        var last = 0L
        val err = GoldEdition.install(File(pkg!!), game!!) { p -> if (p.done - last > 1_000_000_000L) { last = p.done; println("${p.done}/${p.total} ${p.file}") } }
        assertNull(err)
        assertTrue(GoldEdition.installed(game))
        System.getenv("GOLD_EXPECT")?.let { exp ->
            var n = 0
            for (rel in listOf("tomb123.exe", "1/tomb1.dll", "2/tomb2.dll", "3/tomb3.dll", "2/SFX/MAIN.SFX", "1/FMV/HD/CAFE.OGV")) {
                assertEquals(rel, sha(File(exp, rel)), sha(File(game, rel)))
                n++
            }
            File(exp, "3/TEX").listFiles()!!.sortedBy { it.name }.filterIndexed { i, _ -> i % 97 == 0 }.forEach {
                assertEquals(it.name, sha(it), sha(File(game, "3/TEX/" + it.name)))
                n++
            }
            println("compared $n files")
        }
        assertNull(GoldEdition.remove(game))
        assertEquals(before, sha(File(game, "1/tomb1.dll")))
        assertTrue(!File(game, GoldEdition.BACKUP).exists())
    }
}
