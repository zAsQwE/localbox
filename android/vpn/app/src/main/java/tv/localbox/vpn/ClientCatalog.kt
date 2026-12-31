package tv.localbox.vpn

import android.content.Context
import java.io.File

object ClientCatalog {
    const val DIRECTORY = "client"
    fun engine(context: Context)=File(context.filesDir,"engine").apply { mkdirs() }
    fun ready(context: Context): Boolean {
        val engine = engine(context)
        val choice = runCatching { File(engine, "client-choice.txt").readText() }.getOrNull()
        val directory = if (choice == "client-ru") "client-ru" else DIRECTORY
        return File(engine, "$directory/index.html").isFile
    }
    fun activate(context: Context) {
        val engine = engine(context)
        require(File(engine, "$DIRECTORY/index.html").isFile) { "Клиент ещё не скачан" }
        val temp = File(engine, "client-choice.txt.new").apply { writeText(DIRECTORY) }
        check(temp.renameTo(File(engine, "client-choice.txt"))) { "Не удалось выбрать клиент" }
        context.getSharedPreferences("localbox",0).edit().putString("clientDirectory", DIRECTORY).apply()
    }
}
