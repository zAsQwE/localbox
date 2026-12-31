package tv.localbox.vpn

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract
import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipInputStream

object ClientImport {
    private const val MAX_FILES = 150000
    fun copyLimited(input: InputStream, output: OutputStream, limit: Long): Long {
        val buffer = ByteArray(65536)
        var copied = 0L
        while (true) {
            val count = input.read(buffer)
            if (count < 0) break
            copied += count
            require(copied <= limit) { "Файл слишком большой или не хватает свободного места" }
            output.write(buffer, 0, count)
        }
        return copied
    }

    fun destination(base: File, name: String): File {
        require(!name.contains('\\') && !name.startsWith('/')) { "Недопустимый путь в ZIP" }
        val file = File(base, name).canonicalFile
        require(file.path.startsWith(base.canonicalPath + File.separator)) { "ZIP выходит за пределы папки клиента" }
        return file
    }

    fun install(input: InputStream, engine: File, directory: String = ClientCatalog.DIRECTORY, cancelled: () -> Boolean = { false }, progress: (String) -> Unit = {}, requireMain: Boolean = false, revision: String? = null): String {
        require(directory in setOf("client", "client-ru"))
        engine.mkdirs()
        val stage = File(engine, "$directory-import").apply { deleteRecursively(); mkdirs() }
        var bytes = 0L
        var files = 0
        try {
            ZipInputStream(input).use { zip ->
                val budget = budget(engine)
                while (true) {
                    ClientDownload.checkCancelled(cancelled)
                    val entry = zip.nextEntry ?: break
                    require(++files <= MAX_FILES) { "Слишком много файлов в ZIP" }
                    val output = destination(stage, entry.name)
                    if (entry.isDirectory) output.mkdirs()
                    else {
                        output.parentFile?.mkdirs()
                        output.outputStream().use { bytes += copyLimited(zip, it, budget-bytes) }
                    }
                    zip.closeEntry()
                    if (files % 250 == 0) progress("Распаковка: $files файлов, ${bytes / (1024*1024)} МБ")
                }
            }
            return publish(engine, stage, directory, "ZIP", requireMain, cancelled, files, revision)
        } finally { stage.deleteRecursively() }
    }

    /** A client folder chosen in the system picker (already unpacked); same layout rules as for a ZIP. */
    fun installTree(resolver: ContentResolver, tree: Uri, engine: File, directory: String = ClientCatalog.DIRECTORY, cancelled: () -> Boolean = { false }, progress: (String) -> Unit = {}): String {
        require(directory in setOf("client", "client-ru"))
        engine.mkdirs()
        val stage = File(engine, "$directory-import").apply { deleteRecursively(); mkdirs() }
        val budget = budget(engine)
        var bytes = 0L
        var files = 0
        val columns = arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE)
        fun copy(parent: Uri, into: File, depth: Int) {
            require(depth <= 32) { "Папка слишком глубоко вложена" }
            val cursor = resolver.query(parent, columns, null, null, null) ?: error("Не удалось прочитать папку")
            cursor.use {
                while (it.moveToNext()) {
                    ClientDownload.checkCancelled(cancelled)
                    val id = it.getString(0) ?: continue
                    val name = it.getString(1)?.takeIf { s -> s.isNotEmpty() && s != "." && s != ".." } ?: continue
                    val output = destination(stage, (into.relativeTo(stage).path + "/" + name).trimStart('/'))
                    if (it.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR) {
                        output.mkdirs(); copy(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id), output, depth + 1); continue
                    }
                    require(++files <= MAX_FILES) { "Слишком много файлов в папке" }
                    output.parentFile?.mkdirs()
                    val document = DocumentsContract.buildDocumentUriUsingTree(tree, id)
                    resolver.openInputStream(document)?.use { input -> output.outputStream().use { bytes += copyLimited(input, it, budget - bytes) } }
                        ?: error("Не удалось прочитать $name")
                    if (files % 250 == 0) progress("Копирование: $files файлов, ${bytes / (1024*1024)} МБ")
                }
            }
        }
        try {
            copy(DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)), stage, 0)
            return publish(engine, stage, directory, "папке", false, cancelled, files)
        } finally { stage.deleteRecursively() }
    }

    private fun budget(engine: File) = (engine.usableSpace - 128L*1024*1024).coerceAtMost(6L*1024*1024*1024).also { require(it > 0) { "Недостаточно свободного места" } }

    /** Swaps the staged client in once it contains an index.html; returns the number of files. */
    private fun publish(engine: File, stage: File, directory: String, source: String, requireMain: Boolean, cancelled: () -> Boolean, files: Int, revision: String? = null): String {
        val previous = File(engine, "$directory-previous")
        val target = File(engine, directory)
        val indexes = stage.walkTopDown().maxDepth(5).filter { it.isFile && it.name == "index.html" }.toList()
        val index = indexes.minByOrNull { it.relativeTo(stage).path.count { ch -> ch == File.separatorChar } }
            ?: error("В $source не найден index.html. Выберите ZIP или папку веб-клиента")
        val from = index.parentFile!!
        require(!requireMain || File(from, "main").isDirectory) { "В архиве клиента нет папки main" }
        ClientDownload.recordRevision(from, revision)
        ClientDownload.checkCancelled(cancelled)
        if (target.exists()) {
            previous.deleteRecursively()
            require(target.renameTo(previous)) { "Не удалось сохранить предыдущий клиент" }
        }
        try {
            require(from.renameTo(target)) { "Не удалось разместить веб-клиент" }
        } catch (error: Exception) {
            previous.renameTo(target)
            throw error
        }
        previous.deleteRecursively()
        return "Добавлено файлов: $files"
    }
}
