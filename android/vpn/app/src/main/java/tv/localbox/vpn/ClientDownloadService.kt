package tv.localbox.vpn

import android.app.*
import android.content.Intent
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import java.io.File
import java.util.concurrent.CancellationException
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.zip.ZipFile

class ClientDownloadService : Service() {
    companion object {
        const val CANCEL="tv.localbox.client.CANCEL"
        @Volatile var active=false
        @Volatile var status=""
        @Volatile var percent=-1
        @Volatile var cancelRequested=false
    }
    private val worker=Executors.newSingleThreadExecutor()
    private val cancelled=AtomicBoolean(false)
    private var lastNotification=0L
    @Volatile private var destroyed=false
    override fun onBind(intent: Intent?): IBinder?=null
    override fun onStartCommand(intent: Intent?,flags: Int,startId: Int): Int {
        if(intent?.action==CANCEL) { if(!active) { stopSelf();return START_NOT_STICKY };cancelRequested=true;cancelled.set(true);status="Останавливаю загрузку…";return START_NOT_STICKY }
        if(active) return START_NOT_STICKY
        if(ServerService.running || ServerService.busy) { status="Остановите сервер перед заменой клиента";stopSelf();return START_NOT_STICKY }
        active=true;cancelRequested=false;cancelled.set(false);status="Проверяю GitHub…";percent=-1
        if(Build.VERSION.SDK_INT>=26) getSystemService(NotificationManager::class.java).createNotificationChannel(NotificationChannel("localbox-client","Загрузка клиента",NotificationManager.IMPORTANCE_LOW))
        startForeground(3,notification())
        worker.execute {
            val file=File(cacheDir,"client-download.zip.part")
            try {
                synchronized(ApkWork) {
                    val plan=ClientDownload.plan()
                    ClientDownload.checkCancelled { cancelled.get() }
                    val engine = ClientCatalog.engine(this)
                    val existing = ClientDownload.installedRevision(File(engine, ClientCatalog.DIRECTORY))
                    if (existing == plan.revision) {
                        ClientCatalog.activate(this)
                        report("Последняя версия клиента уже установлена (${plan.revision.take(7)})")
                    } else {
                        report("Скачиваю LocalBox Controller…")
                        ClientDownload.download(plan,file,{cancelled.get()}) { size,total ->
                            percent=if(total>0) (size*100/total).toInt() else -1
                            report("LocalBox Controller: ${if(percent>=0) "$percent% · " else ""}${size/(1024*1024)} МБ")
                        }
                        percent=-1;report("Распаковываю клиент…")
                        // Validate the ZIP directory even when GitHub omits Content-Length.
                        ZipFile(file).use { require(it.size() > 0) { "Архив клиента пуст" } }
                        ClientImport.install(file.inputStream(), engine, cancelled = { cancelled.get() }, progress = ::report, revision = plan.revision)
                        ClientCatalog.activate(this)
                        val action = if (existing == null) "установлен" else "обновлён"
                        report("LocalBox Controller $action (${plan.revision.take(7)})")
                    }
                }
            } catch(_: CancellationException) { report("Загрузка отменена. Прежний клиент сохранён") }
            catch(e: Exception) { report("Не удалось установить клиент: ${e.message}") }
            finally { file.delete();active=false;percent=-1;stopSelf() }
        }
        return START_NOT_STICKY
    }
    private fun report(value: String) {
        status=value
        val now=System.currentTimeMillis()
        if(!destroyed && active && now-lastNotification>=1000) { getSystemService(NotificationManager::class.java).notify(3,notification());lastNotification=now }
    }
    private fun notification(): Notification {
        val open=PendingIntent.getActivity(this,0,Intent(this,MainActivity::class.java),PendingIntent.FLAG_IMMUTABLE)
        val stop=PendingIntent.getService(this,0,Intent(this,ClientDownloadService::class.java).setAction(CANCEL),PendingIntent.FLAG_IMMUTABLE)
        return NotificationCompat.Builder(this,"localbox-client").setSmallIcon(android.R.drawable.stat_sys_download)
            .setContentTitle("LocalBox · веб-клиент").setContentText(status).setContentIntent(open).setOngoing(true)
            .setProgress(100,percent.coerceAtLeast(0),percent<0).addAction(android.R.drawable.ic_menu_close_clear_cancel,"Отменить",stop).build()
    }
    override fun onDestroy() { destroyed=true;cancelled.set(true);worker.shutdown();stopForeground(STOP_FOREGROUND_REMOVE);super.onDestroy() }
}
