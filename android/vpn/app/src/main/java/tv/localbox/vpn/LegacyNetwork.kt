package tv.localbox.vpn

/** Keep the existing edition's service shutdown behavior unchanged. Excluded from LAN. */
internal object NetworkShutdown {
    fun stop(context: android.content.Context) { LocalVpnService.requestStop(context) }
}
