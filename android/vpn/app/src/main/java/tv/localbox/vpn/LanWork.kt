package tv.localbox.vpn

/** Shared lock for client imports/downloads in the LAN edition. No APK operations. */
object ApkWork { @Volatile var importing=false }

/** The LAN edition owns no network interception to tear down with the server. */
internal object NetworkShutdown { fun stop(context: android.content.Context) = Unit }
