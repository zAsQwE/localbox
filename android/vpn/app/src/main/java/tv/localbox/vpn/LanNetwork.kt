package tv.localbox.vpn

import android.content.Context
import android.net.Uri
import java.net.Inet4Address
import java.net.NetworkInterface

/** Advertise a reachable LAN address, never cellular, a VPN, or loopback. */
object LanNetwork {
    data class Address(val host: String,val device: String) {
        override fun toString() = "$host · $device"
    }
    fun privateV4(value: String): Boolean {
        val parts=value.split('.').map { it.toIntOrNull() ?: return false }
        if(parts.size!=4 || parts.any { it !in 0..255 }) return false
        return parts[0]==10 || (parts[0]==172 && parts[1] in 16..31) || (parts[0]==192 && parts[1]==168)
    }
    fun eligible(device: String,host: String): Boolean {
        val name=device.lowercase()
        return privateV4(host) && !name.startsWith("tun") && !name.startsWith("tap") &&
            !name.startsWith("ppp") && !name.contains("rmnet") && !name.startsWith("pdp") &&
            !name.startsWith("p2p") && !name.startsWith("v4-") && !name.startsWith("clat") &&
            !name.startsWith("wg") && !name.startsWith("utun") && !name.startsWith("ipsec") &&
            !name.startsWith("ccmni") && !name.startsWith("wwan")
    }
    fun ranked(addresses: List<Address>): List<Address> = addresses.filter { eligible(it.device,it.host) }
        .distinctBy { it.host }.sortedWith(compareBy<Address> {
            val name=it.device.lowercase()
            when { name.startsWith("ap") || name.startsWith("swlan") || name.contains("softap") -> 0
                name.startsWith("wlan") || name.startsWith("wifi") || name.startsWith("eth") -> 1
                else -> 2 }
        }.thenBy { it.device }.thenBy { it.host })
    fun addresses(): List<Address> = try {
        ranked(NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }
            .flatMap { device -> device.inetAddresses.toList().filterIsInstance<Inet4Address>()
                .mapNotNull { address -> address.hostAddress?.let { Address(it,device.name) } } })
    } catch(_: Exception) { emptyList() }
    fun host(context: Context): String? {
        val preferred=context.getSharedPreferences("localbox",0).getString("lanAddress","")
        return selectedHost(addresses(),preferred)
    }
    fun selectedHost(choices: List<Address>,preferred: String?): String? {
        val available=ranked(choices)
        return available.firstOrNull { it.host==preferred }?.host ?: available.firstOrNull()?.host
    }
    fun currentLink(context: Context,url: String): Boolean {
        val expected=host(context) ?: return false
        return runCatching { Uri.parse(url).host==expected }.getOrDefault(false)
    }
    fun wifiQr(ssid: String,password: String): String {
        fun escape(text: String)=text.replace("\\","\\\\").replace(";","\\;").replace(",","\\,").replace(":","\\:").replace("\"","\\\"")
        return "WIFI:T:WPA;S:${escape(ssid)};P:${escape(password)};;"
    }
}
