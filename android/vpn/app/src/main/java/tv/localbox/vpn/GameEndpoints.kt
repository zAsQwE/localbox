package tv.localbox.vpn

/** Only known Jackbox game services, never arbitrary download/store hosts. */
object GameEndpoints {
    private val hosts = listOf(
        "ecast.jackboxgames.com", "ecast-prod-use2.jackboxgames.com", "ecast.jackbox.tv",
        "blobcast.jackboxgames.com", "blobcast.jackbox.tv", "api.jackbox.tv", "bc.jackbox.tv",
        "jb-ecast.klucva.ru", "server.rujackbox.loamfy.com", "jack.nevpn2.fenst4r.live", "jack.fenst4r.live"
    )
    // Every official environment: us.blobcast.jackboxgames.com, blobcast-test.jackboxgames.com,
    // ecast-prod-use2.jackboxgames.com, ecast.jackbox.tv.
    private const val OFFICIAL = "(?:[a-z0-9-]+\\.)*(?:blobcast|ecast)(?:-[a-z0-9]+)*(?:\\.jackboxgames\\.com|\\.jackbox\\.tv)"
    val authorityPattern = "(?:" + (hosts + listOf("127.0.0.1", "localhost")).joinToString("|") { Regex.escape(it) } +
        "|$OFFICIAL)(?::[0-9]{1,5})?"
    private val authority = Regex("^$authorityPattern$", RegexOption.IGNORE_CASE)
    fun isAuthority(value: String) = authority.matches(value)
    // Paths of the game API: Ecast REST and TTS, plus the Blobcast REST endpoints that the games of
    // JPP3+ call straight from their SWF (access token, room info, storage, artifacts) through the URL queue.
    const val API_PATHS = "/api/v2(?:/|[?#]|$)|/tts/generate(?:[?#]|$)|/(?:room|accessToken|artifact|storage|socket\\.io|crossdomain\\.xml)(?:/|[?#]|$)"
    private val apiPath = Regex("^(?:$API_PATHS)")
    // Preserve encoded path/query exactly. An authority-only string is also a valid API base.
    val literal = Regex("^(https?|wss?)://($authorityPattern)(/[^\\s]*)?$", RegexOption.IGNORE_CASE)
    fun rewriteLiteral(value: String, port: Int): String? {
        val match = literal.matchEntire(value) ?: return null
        val tail = match.groups[3]?.value.orEmpty()
        if (tail.isNotEmpty() && tail!="/" && !apiPath.containsMatchIn(tail)) return null
        val scheme = if (match.groupValues[1].lowercase().startsWith("ws")) "ws" else "http"
        return "$scheme://127.0.0.1:$port$tail"
    }

    /** Config keys that name the game server in Scaleform builds: whatever host a build wrote there is the game service. */
    val serverKeys = listOf("serverUrl", "serverURL", "blobcastUrl", "ecastUrl")
    /** [scheme] and host of a server setting; null unless it is a bare host[:port] or an http(s)/ws(s) URL. */
    fun serverHost(value: String): Pair<String, String>? {
        val scheme = if (value.contains("://")) value.substringBefore("://").lowercase() else ""
        if (scheme !in listOf("", "http", "https", "ws", "wss")) return null
        val host = value.substringAfter("://", value).substringBefore('/')
        return if (host.isBlank() || host.any { it.isWhitespace() }) null else scheme to host
    }
    /** LocalBox on the phone speaks plain HTTP/WS, so TLS schemes downgrade along with the host. */
    fun local(scheme: String, port: Int) = when (scheme) {
        "http", "https" -> "http://127.0.0.1:$port"
        "ws", "wss" -> "ws://127.0.0.1:$port"
        else -> "127.0.0.1:$port"
    }
}
