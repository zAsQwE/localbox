package tv.localbox.vpn

import android.Manifest
import android.content.*
import android.content.pm.PackageManager
import android.graphics.Color
import android.net.Uri
import android.os.*
import android.provider.Settings
import android.view.View
import android.widget.*
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.widget.AppCompatButton
import androidx.core.content.ContextCompat
import org.json.JSONObject
import java.io.File
import java.util.concurrent.Executors

/** Ordinary app launch and an OS-owned LAN; no game interception. */
class MainActivity : AppCompatActivity() {
    companion object { @Volatile var inForeground=false }
    private val prefs by lazy { getSharedPreferences("localbox",0) }
    private val handler=Handler(Looper.getMainLooper())
    private val worker=Executors.newSingleThreadExecutor()
    private lateinit var body: LinearLayout
    private lateinit var feedback: TextView
    private lateinit var network: TextView
    private lateinit var hotspotInfo: TextView
    private lateinit var hotspot: AppCompatButton
    private lateinit var wifiQr: AppCompatButton
    private lateinit var selectNetwork: AppCompatButton
    private lateinit var serverStatus: TextView
    private lateinit var server: AppCompatButton
    private lateinit var join: TextView
    private lateinit var room: TextView
    private lateinit var client: TextView
    private lateinit var game: AppCompatButton
    private lateinit var launch: AppCompatButton
    private lateinit var share: AppCompatButton
    private lateinit var player: AppCompatButton
    private lateinit var qr: ImageView
    private lateinit var closeQr: AppCompatButton
    private lateinit var showQr: AppCompatButton
    private var settings: AppSettings?=null
    private var roomInfo: JSONObject?=null
    private var joined=""
    private var lastQr=""
    private var pending=false
    private var pendingAt=0L
    private val notifications=registerForActivityResult(ActivityResultContracts.RequestPermission()) { }
    private val wifiPermission=registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { result ->
        if(result.values.all { it }) startHotspot()
        else feedback.text="Разрешение для точки доступа не выдано. Можно включить её в настройках Android"
    }
    private val overlayPermission=registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        prefs.edit().putBoolean("overlayQr",Settings.canDrawOverlays(this)).apply()
    }
    private val importZip=registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) importClient { engine ->
            ClientImport.install(contentResolver.openInputStream(uri) ?: error("Не удалось открыть ZIP"), engine)
        }
    }
    private val importFolder = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) importClient { engine -> ClientImport.installTree(contentResolver, uri, engine) }
    }
    private fun importClient(install: (File) -> String) {
        if (locked()) return
        ApkWork.importing=true;feedback.text="Импортирую веб-клиент…";refresh()
        worker.execute {
            val result=runCatching {
                synchronized(ApkWork) {
                    val count = install(ClientCatalog.engine(this))
                    ClientCatalog.activate(this)
                    "$count. Клиент готов"
                }
            }
            ApkWork.importing=false
            handler.post { if(!isDestroyed) { feedback.text=result.getOrElse { "Ошибка импорта: ${it.message}" };refresh() } }
        }
    }
    private val poll=object : Runnable {
        override fun run() { refresh();handler.postDelayed(this,1000) }
    }
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState);supportActionBar?.hide()
        // Avoid the port commonly occupied by Android's wireless debugging daemon.
        if(!prefs.contains("gamePort")) prefs.edit().putInt("gamePort",5557).apply()
        body=LinearLayout(this).apply { orientation=LinearLayout.VERTICAL;setPadding(dp(24),dp(24),dp(24),dp(24));setBackgroundColor(Color.rgb(9,11,15)) }
        setContentView(ScrollView(this).apply { addView(body) })
        label("LocalBox LAN",30f)
        label("Сервер и игроки в одной Wi-Fi-сети")
        button("Настройки",R.id.settings) { openSettings() }
        label("1 · СЕТЬ",20f)
        network=label("")
        selectNetwork=button("Выбрать адрес сети") { chooseAddress() }
        hotspot=button("Создать точку доступа") { toggleHotspot() }
        hotspotInfo=label("")
        button("Настройки Wi-Fi / точки доступа") {
            val tether=Intent("android.settings.TETHER_SETTINGS")
            try { startActivity(tether) } catch(_: Exception) { startActivity(Intent(Settings.ACTION_WIRELESS_SETTINGS)) }
        }
        wifiQr=button("QR подключения к Wi-Fi") {
            if(LanHotspotService.active) {
                val image=ImageView(this).apply { setImageBitmap(RoomQr.bitmap(LanNetwork.wifiQr(LanHotspotService.ssid,LanHotspotService.password)));setPadding(dp(16),dp(16),dp(16),dp(16)) }
                AlertDialog.Builder(this).setTitle(LanHotspotService.ssid).setView(image).setPositiveButton("Закрыть",null).show()
            } else feedback.text="Включите точку доступа LocalBox или подключите игроков к своей сети вручную"
        }
        label("2 · СЕРВЕР",20f)
        serverStatus=label("",20f,R.id.serverStatus)
        server=button("Запустить сервер",R.id.serverToggle) { toggleServer() }
        client=label("",16f,R.id.clientInfo)
        button("Скачать или импортировать веб-клиент",R.id.importClient) { openSettings() }
        label("3 · ИГРА",20f)
        game=button(prefs.getString("gameLabel","").orEmpty().ifEmpty { "Выбрать установленную игру" },R.id.chooseGame) {
            InstalledApps.show(this,"Установленная игра") { app ->
                prefs.edit().putString("gamePackage",app.packageName).putString("gameLabel",app.label).apply();game.text=app.label;refresh()
            }
        }
        label("Игра должна поддерживать настройку своего сервера. Выбор приложения только открывает его; подключение подтверждается появлением комнаты.")
        button("Адрес сервера для игры на этом телефоне") {
            val address="http://127.0.0.1:${prefs.getInt("gamePort",5557)}"
            AlertDialog.Builder(this).setTitle("Адрес LocalBox").setMessage("$address\n\nУкажите адрес через поддерживаемую настройку игры. Если такой настройки нет, обычный запуск Jackbox не подключит игру к LocalBox.")
                .setPositiveButton("Скопировать") { _,_ -> (getSystemService(CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("LocalBox",address)) }
                .setNegativeButton("Закрыть",null).show()
        }
        launch=button("Открыть игру",R.id.launchGame) {
            val intent=packageManager.getLaunchIntentForPackage(prefs.getString("gamePackage","").orEmpty())
            if(intent==null) feedback.text="Игра не найдена. Установите APK обычным способом и выберите приложение"
            else try { startActivity(intent) } catch(e: Exception) { feedback.text="Не удалось открыть игру: ${e.message}" }
        }
        label("4 · ИГРОКИ",20f)
        label("Игроки подключаются к той же сети, затем открывают ссылку в браузере.")
        join=label("",18f,R.id.joinUrl).apply { setTextIsSelectable(true) }
        room=label("",20f,R.id.roomCode)
        qr=ImageView(this).apply { id=R.id.qr;contentDescription="QR-код входа" }
        body.addView(qr,LinearLayout.LayoutParams(dp(220),dp(220)).apply { gravity=android.view.Gravity.CENTER_HORIZONTAL })
        closeQr=button("Скрыть QR-код",R.id.closeQr) { roomInfo?.let { RoomQr.dismiss(this,it) };refresh() }
        showQr=button("Показать QR-код",R.id.showQr) { prefs.edit().remove("dismissedQr").putBoolean("showQr",true).apply();refresh() }
        share=button("Поделиться ссылкой",R.id.shareClient) {
            if(joined.isNotEmpty()) startActivity(Intent.createChooser(Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT,joined),"Ссылка для игроков"))
        }
        player=button("Играть на этом телефоне",R.id.openClient) { startActivity(Intent(this,PlayerActivity::class.java).putExtra("code",roomInfo?.optString("code"))) }
        feedback=label("Скачайте веб-клиент заранее: локальная точка доступа не раздаёт интернет.",16f,R.id.status)
        refresh()
    }
    private fun locked()=ServerService.running || ServerService.busy || pending || ApkWork.importing || ClientDownloadService.active
    private fun notifyPermission() {
        if(Build.VERSION.SDK_INT>=33 && ContextCompat.checkSelfPermission(this,Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED) notifications.launch(Manifest.permission.POST_NOTIFICATIONS)
    }
    private fun toggleServer() {
        if(ServerService.busy || pending || ApkWork.importing || ClientDownloadService.active) return
        if(ServerService.running) { stopService(Intent(this,ServerService::class.java));return }
        val host=LanNetwork.host(this)
        if(host==null) { feedback.text="Подключитесь к Wi-Fi или создайте точку доступа и дождитесь её адреса";return }
        if(LanHotspotService.starting) { feedback.text="Дождитесь включения точки доступа";return }
        if(!ClientCatalog.ready(this)) { feedback.text="Сначала скачайте или импортируйте веб-клиент в настройках";return }
        val gamePort=prefs.getInt("gamePort",5557);val webPort=prefs.getInt("webPort",8080)
        Ports.error(gamePort,webPort)?.let { feedback.text=it;return }
        notifyPermission();pending=true;pendingAt=SystemClock.elapsedRealtime();ServerService.error=""
        try {
            ContextCompat.startForegroundService(this,Intent(this,ServerService::class.java).setAction(ServerService.START)
                .putExtra("host",host).putExtra("gamePort",gamePort).putExtra("webPort",webPort))
        } catch(e: Exception) { pending=false;feedback.text="Не удалось запустить сервер: ${e.message}" }
        refresh()
    }
    private fun toggleHotspot() {
        if(LanHotspotService.active) { stopService(Intent(this,LanHotspotService::class.java));return }
        if(locked()) { feedback.text="Остановите сервер перед сменой сети";return }
        if(Build.VERSION.SDK_INT<26) { startActivity(Intent(Settings.ACTION_WIRELESS_SETTINGS));return }
        val needed=if(Build.VERSION.SDK_INT>=33) arrayOf(Manifest.permission.NEARBY_WIFI_DEVICES)
            else arrayOf(Manifest.permission.ACCESS_FINE_LOCATION,Manifest.permission.ACCESS_COARSE_LOCATION)
        if(needed.any { ContextCompat.checkSelfPermission(this,it)!=PackageManager.PERMISSION_GRANTED }) wifiPermission.launch(needed)
        else startHotspot()
    }
    private fun startHotspot() {
        if(locked()) { feedback.text="Остановите сервер перед сменой сети";return }
        try { ContextCompat.startForegroundService(this,Intent(this,LanHotspotService::class.java).setAction(LanHotspotService.START)) }
        catch(e: Exception) { feedback.text="Не удалось создать сеть: ${e.message}" }
    }
    private fun chooseAddress() {
        if(locked()) return
        val choices=LanNetwork.addresses()
        if(choices.isEmpty()) { feedback.text="Адресов локальной сети пока нет";return }
        AlertDialog.Builder(this).setTitle("Адрес для игроков").setItems(choices.map { it.toString() }.toTypedArray()) { _,which ->
            prefs.edit().putString("lanAddress",choices[which].host).apply();refresh()
        }.setNegativeButton("Отмена",null).show()
    }
    private fun openSettings() {
        settings?.close()
        settings=AppSettings(this,{ _,_ -> refresh() },{
            if(locked()) feedback.text="Остановите сервер и дождитесь завершения импорта"
            else { notifyPermission();ContextCompat.startForegroundService(this,Intent(this,ClientDownloadService::class.java)) }
        },{
            if(!locked()) importZip.launch(arrayOf("*/*"))
        },{
            if(!locked()) importFolder.launch(null)
        },{ overlayPermission.launch(Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,Uri.parse("package:$packageName"))) }).also { it.open() }
    }
    private fun refresh() {
        val running=ServerService.running
        if(running || ServerService.busy || ServerService.error.isNotEmpty() || (pending && SystemClock.elapsedRealtime()-pendingAt>15000)) pending=false
        serverStatus.text=when { ServerService.busy || pending -> "Сервер меняет состояние…";running -> "Сервер работает";ServerService.error.isNotEmpty() -> "Ошибка: ${ServerService.error}";else -> "Сервер остановлен" }
        server.text=if(running) "Остановить сервер" else "Запустить сервер"
        server.isEnabled=!pending && !ServerService.busy && !ApkWork.importing && !ClientDownloadService.active && !LanHotspotService.starting
        network.text=LanNetwork.host(this)?.let { "Адрес сети: $it" } ?: "Локальная сеть не найдена"
        selectNetwork.isEnabled=!locked();hotspot.isEnabled=!locked() && !LanHotspotService.starting
        hotspot.text=if(LanHotspotService.active) "Выключить точку доступа" else "Создать точку доступа"
        hotspotInfo.text=when { LanHotspotService.starting -> "Создаю сеть…";LanHotspotService.active -> "Сеть: ${LanHotspotService.ssid}\nПароль: ${LanHotspotService.password}\nБез доступа к интернету";else -> LanHotspotService.error }
        hotspotInfo.visibility=if(hotspotInfo.text.isEmpty()) View.GONE else View.VISIBLE
        wifiQr.isEnabled=LanHotspotService.active
        val info=if(running) runCatching { JSONObject(NativeServer.status()) }.getOrNull() else null
        roomInfo=info?.optJSONObject("room")
        val advertised=roomInfo?.optString("joinUrl") ?: info?.optString("joinUrl").orEmpty()
        val reachable=running && LanNetwork.currentLink(this,advertised)
        joined=if(reachable) advertised else ""
        join.text=when { running && !reachable -> "Сеть изменилась. Остановите и заново запустите сервер для нового адреса";joined.isNotEmpty() -> joined;else -> "Адрес появится после запуска сервера" }
        room.text=roomInfo?.let { "Комната ${it.optString("code")} · ${it.optInt("playerCount")}/${it.optInt("maxPlayers")}" } ?: "Ожидаю подключения игры"
        val ready=ClientCatalog.ready(this)
        client.text=when { ApkWork.importing -> "Импортирую веб-клиент…";ClientDownloadService.active -> ClientDownloadService.status;ready -> "Веб-клиент готов";else -> "Веб-клиент ещё не установлен" }
        launch.isEnabled=running && !prefs.getString("gamePackage","").isNullOrEmpty()
        player.isEnabled=running && ready;share.isEnabled=reachable && ready
        val visible=reachable && RoomQr.visible(this,roomInfo)
        qr.visibility=if(visible) View.VISIBLE else View.GONE
        closeQr.visibility=qr.visibility
        showQr.visibility=if(reachable && ready && roomInfo?.optBoolean("qrVisible")==true && !visible) View.VISIBLE else View.GONE
        if(visible && joined!=lastQr) { qr.setImageBitmap(RoomQr.bitmap(joined));lastQr=joined }
    }
    private fun label(text: String,size: Float=16f,viewId: Int=View.NO_ID)=TextView(this).apply {
        id=viewId;this.text=text;textSize=size;setTextColor(Color.rgb(224,229,240));setPadding(0,dp(12),0,dp(8));body.addView(this)
    }
    private fun button(text: String,viewId: Int=View.NO_ID,action: ()->Unit)=AppCompatButton(this).apply {
        id=viewId;this.text=text;setOnClickListener { action() };body.addView(this,LinearLayout.LayoutParams(-1,-2))
    }
    private fun dp(value: Int)=(value*resources.displayMetrics.density).toInt()
    override fun onResume() { super.onResume();inForeground=true;handler.post(poll) }
    override fun onPause() { inForeground=false;handler.removeCallbacks(poll);super.onPause() }
    override fun onDestroy() { settings?.close();worker.shutdown();super.onDestroy() }
}
