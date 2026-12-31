package tv.localbox.vpn

import org.jf.dexlib2.AccessFlags
import org.jf.dexlib2.Opcode
import org.jf.dexlib2.immutable.*
import org.jf.dexlib2.immutable.instruction.*
import org.jf.dexlib2.immutable.reference.*
import org.jf.dexlib2.writer.io.MemoryDataStore
import org.jf.dexlib2.writer.pool.DexPool
import org.junit.Assert.*
import org.junit.Test
import java.io.File
import java.nio.file.Files
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream

/** Blobcast packs (JPP1–4) without private fixtures: the shape of their Java network client and configs. */
class BlobcastPatchTest {
    private val client="Lcom/jackboxgames/blobcast/BlobCastClient;"
    private val queue="Lcom/jackboxgames/jbgplayer/JNIUrlQueueManager;"
    private val delegate="Lcom/jackboxgames/blobcast/IBlobCastClientDelegate;"
    private val socket="Lcom/koushikdutta/async/http/socketio/SocketIOClient;"

    /** The straight-line constructor stores `url` in `_url`; `connectToService` appends the SSL/plain ports. */
    private fun blobcastClient()=ImmutableClassDef(client,AccessFlags.PUBLIC.value,"Ljava/lang/Object;",listOf(delegate),null,emptySet(),listOf(
        ImmutableField(client,"_socket",socket,AccessFlags.PRIVATE.value,null,emptySet(),emptySet()),
        ImmutableField(client,"_url","Ljava/lang/String;",AccessFlags.PRIVATE.value,null,emptySet(),emptySet())
    ),listOf(
        ImmutableMethod(client,"<init>",listOf(delegate,"Ljava/lang/String;","Ljava/lang/String;","Ljava/lang/String;","Z").map { ImmutableMethodParameter(it,emptySet(),null) },"V",AccessFlags.PUBLIC.value,emptySet(),emptySet(),
            ImmutableMethodImplementation(8,listOf(
                ImmutableInstruction22c(Opcode.IPUT_OBJECT,4,2,ImmutableFieldReference(client,"_url","Ljava/lang/String;")),
                ImmutableInstruction10x(Opcode.RETURN_VOID)),emptyList(),emptyList())),
        ImmutableMethod(client,"connectToService",emptyList(),"V",AccessFlags.PRIVATE.value,emptySet(),emptySet(),
            ImmutableMethodImplementation(6,listOf(
                ImmutableInstruction21c(Opcode.CONST_STRING,0,ImmutableStringReference(":38202")),
                ImmutableInstruction21c(Opcode.CONST_STRING,1,ImmutableStringReference(":38203")),
                ImmutableInstruction21c(Opcode.CONST_STRING,2,ImmutableStringReference("https://")),
                ImmutableInstruction10x(Opcode.RETURN_VOID)),emptyList(),emptyList()))
    ))

    /** The URL queue is the same class in every Scaleform pack; only Ecast packs add the socket bridge. */
    private fun urlQueue()=ImmutableClassDef(queue,AccessFlags.PUBLIC.value,"Ljava/lang/Object;",emptyList(),null,emptySet(),listOf(
        ImmutableField(queue,"vUrlQueue","Ljava/util/HashMap;",AccessFlags.PRIVATE.value or AccessFlags.STATIC.value,null,emptySet(),emptySet())
    ),listOf(
        ImmutableMethod(queue,"QueueUrl",listOf("I","Ljava/lang/String;","[B","I","[Ljava/lang/String;").map { ImmutableMethodParameter(it,emptySet(),null) },"V",AccessFlags.PUBLIC.value,emptySet(),emptySet(),
            ImmutableMethodImplementation(9,listOf(
                ImmutableInstruction35c(Opcode.INVOKE_VIRTUAL,1,8,0,0,0,0,ImmutableMethodReference(queue,"ProcessNextUrl",emptyList(),"V")),
                ImmutableInstruction10x(Opcode.RETURN_VOID)),emptyList(),emptyList())),
        ImmutableMethod(queue,"ProcessNextUrl",emptyList(),"V",AccessFlags.PUBLIC.value,emptySet(),emptySet(),
            ImmutableMethodImplementation(1,listOf(ImmutableInstruction10x(Opcode.RETURN_VOID)),emptyList(),emptyList())),
        ImmutableMethod(queue,"UrlQueueCallback",listOf("I","I","I","[B").map { ImmutableMethodParameter(it,emptySet(),null) },"V",AccessFlags.PUBLIC.value or AccessFlags.NATIVE.value,emptySet(),emptySet(),null)
    ))

    private fun encode(classes: List<org.jf.dexlib2.iface.ClassDef>): ByteArray {
        val store=MemoryDataStore();DexPool.writeTo(store,ImmutableDexFile(org.jf.dexlib2.Opcodes.getDefault(),classes));return store.data
    }
    private fun apk(file: File,dex: ByteArray,config: String?=null) {
        ZipOutputStream(file.outputStream()).use { z ->
            z.putNextEntry(ZipEntry("classes.dex"));z.write(dex);z.closeEntry()
            if(config!=null) { z.putNextEntry(ZipEntry("assets/config.jet"));z.write(config.toByteArray());z.closeEntry() }
        }
    }
    private fun strings(bytes: ByteArray): List<String> = org.jf.dexlib2.dexbacked.DexBackedDexFile.fromInputStream(org.jf.dexlib2.Opcodes.getDefault(),bytes.inputStream().buffered()).classes.flatMap { c ->
        c.methods.flatMap { m -> m.implementation?.instructions?.mapNotNull { i -> ((i as? org.jf.dexlib2.iface.instruction.ReferenceInstruction)?.reference as? org.jf.dexlib2.iface.reference.StringReference)?.string }?.toList() ?: emptyList() }
    }

    @Test fun blobcastGameWithTheSharedUrlQueueIsSupportedAndRedirected() {
        val directory=Files.createTempDirectory("localbox-blobcast").toFile()
        try {
            val config="""{"serverUrl":"blobcast-test.jackboxgames.com","isBundle":"true","downloadUrl":"https://downloads.example/pack.zip"}"""
            val game=File(directory,"game.apk");apk(game,encode(listOf(blobcastClient(),urlQueue())),config)
            val analysis=ApkPatch.analyze(listOf(game))
            assertTrue(analysis.reason,analysis.supported)
            assertTrue(analysis.blobcast);assertFalse(analysis.ecast)
            assertTrue(analysis.reason,analysis.reason.contains("Blobcast"))
            assertEquals(mapOf("assets/config.jet" to listOf("serverUrl" to "blobcast-test.jackboxgames.com")),ApkPatch.configServers(listOf(game)))
            val original=ZipFile(game).use { it.getInputStream(it.getEntry("classes.dex")).use { s -> s.readBytes() } }
            val patched=NetworkDex.patch(original,5557)
            assertTrue(NetworkDex.inspect(patched).blobcast)
            val text=strings(patched)
            assertTrue("http://127.0.0.1:5557/room" in text)
            assertFalse(text.contains(":38202"));assertFalse(text.contains(":38203"))
        } finally { directory.deleteRecursively() }
    }
    @Test fun urlQueueWithoutAnyClientStaysUnsupported() {
        val directory=Files.createTempDirectory("localbox-queue").toFile()
        try {
            val only=File(directory,"queue.apk");apk(only,encode(listOf(urlQueue())))
            val analysis=ApkPatch.analyze(listOf(only))
            assertFalse(analysis.supported)
            assertTrue(analysis.reason,analysis.reason.contains("HTTP-очередь"))
            assertTrue(NetworkDex.inspect(encode(listOf(urlQueue()))).ecastHttp)
        } finally { directory.deleteRecursively() }
    }
    @Test fun blobcastDexWithoutTheQueueNeedsNoEcastBridge() {
        // A Blobcast client on its own (e.g. JPP1 without the later URL queue) is still a complete game.
        val game=File(Files.createTempDirectory("localbox-bc").toFile(),"bc.apk");apk(game,encode(listOf(blobcastClient())))
        try {
            val analysis=ApkPatch.analyze(listOf(game))
            assertTrue(analysis.reason,analysis.supported);assertTrue(analysis.blobcast)
        } finally { game.parentFile.deleteRecursively() }
    }
}
