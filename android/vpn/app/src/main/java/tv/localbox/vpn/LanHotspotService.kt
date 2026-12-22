package tv.localbox.vpn

import android.app.*
import android.content.Intent
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import androidx.core.app.NotificationCompat

/** An OS-managed local network. No routing interception or game modifications. */
class LanHotspotService : Service() {
    companion object {
        const val START="tv.localbox.lan.HOTSPOT_START"
        @Volatile var active=false
        @Volatile var starting=false
        @Volatile var ssid=""
        @Volatile var password=""
        @Volatile var error=""
    }
    private var reservation: WifiManager.LocalOnlyHotspotReservation?=null
    private var generation=0
    override fun onBind(intent: Intent?): IBinder?=null
    override fun onStartCommand(intent: Intent?,flags: Int,startId: Int): Int {
        if(Build.VERSION.SDK_INT<26 || intent?.action!=START) { stopSelf();return START_NOT_STICKY }
        if(active || starting) return START_NOT_STICKY
        getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel("localbox-hotspot","Сеть для игроков",NotificationManager.IMPORTANCE_LOW))
        val open=PendingIntent.getActivity(this,0,Intent(this,MainActivity::class.java),PendingIntent.FLAG_IMMUTABLE)
        // The stop button is handled by this service, so there is no second network owner.
        val stopIntent=Intent(this,LanHotspotService::class.java).setAction("STOP")
        val stopAction=PendingIntent.getService(this,4,stopIntent,PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        startForeground(4,NotificationCompat.Builder(this,"localbox-hotspot")
            .setSmallIcon(android.R.drawable.stat_notify_sync_noanim).setContentTitle("LocalBox · сеть для игроков")
            .setContentText("Локальная точка доступа без раздачи интернета").setContentIntent(open)
            .addAction(android.R.drawable.ic_media_pause,"Выключить",stopAction).setOngoing(true).build())
        starting=true;error=""
        val request=++generation
        try {
            val wifi=applicationContext.getSystemService(WIFI_SERVICE) as WifiManager
            wifi.startLocalOnlyHotspot(object : WifiManager.LocalOnlyHotspotCallback() {
                override fun onStarted(value: WifiManager.LocalOnlyHotspotReservation) {
                    if(request!=generation) { value.close();return }
                    reservation=value
                    if(Build.VERSION.SDK_INT>=30) {
                        ssid=value.softApConfiguration.ssid.orEmpty()
                        password=value.softApConfiguration.passphrase.orEmpty()
                    } else {
                        @Suppress("DEPRECATION") val config=value.wifiConfiguration
                        ssid=config?.SSID.orEmpty();password=config?.preSharedKey.orEmpty()
                    }
                    active=true;starting=false
                }
                override fun onStopped() { if(request==generation) stopSelf() }
                override fun onFailed(reason: Int) {
                    if(request!=generation) return
                    error=when(reason) {
                        ERROR_NO_CHANNEL -> "Нет свободного Wi-Fi-канала для точки доступа"
                        ERROR_INCOMPATIBLE_MODE -> "Отключите другую раздачу Wi-Fi или используйте уже включённую сеть"
                        ERROR_TETHERING_DISALLOWED -> "Android запрещает приложению создавать точку доступа"
                        else -> "Android не смог создать точку доступа. Используйте настройки сети"
                    }
                    stopSelf()
                }
            },Handler(Looper.getMainLooper()))
        } catch(failure: Exception) {
            error=if(failure is SecurityException) "Для точки доступа нужны разрешение Wi-Fi и, на Android 8–12, включённое местоположение"
                else failure.message ?: "Точка доступа недоступна на этом устройстве"
            stopSelf()
        }
        return START_NOT_STICKY
    }
    override fun onDestroy() {
        generation++
        reservation?.close();reservation=null
        active=false;starting=false;ssid="";password=""
        stopForeground(STOP_FOREGROUND_REMOVE)
        super.onDestroy()
    }
}
