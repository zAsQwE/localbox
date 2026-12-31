package tv.localbox.vpn

import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.json.JSONObject
import java.util.zip.ZipFile

/**
 * Opt-in: the "Patch from installed game" flow. Install the game first and pass its package:
 * `adb shell am instrument -e class InstalledGameDeviceTest -e package com.jackboxgames.JBPP2LoaderRU …`
 */
class InstalledGameDeviceTest {
    @Test fun copyOfInstalledGamePointsToLocalBox() {
        val pkg=InstrumentationRegistry.getArguments().getString("package").orEmpty()
        assumeTrue("Pass the installed game with -e package",pkg.isNotEmpty())
        val context=InstrumentationRegistry.getInstrumentation().targetContext
        val selected=ApkSelection.installed(context,pkg)
        assertEquals(pkg,selected.packageName)
        val analysis=ApkPatch.analyze(selected.files)
        assertTrue(analysis.reason,analysis.supported)
        val result=ApkPatch.create(context,selected,5557)
        assertEquals(if(pkg.endsWith(".localbox")) pkg else "$pkg.localbox",result.packageName)
        assertEquals(pkg,result.originalPackage)
        val info=context.packageManager.getPackageArchiveInfo(result.files.first().absolutePath,0)!!
        assertEquals(result.packageName,info.packageName)
        assertEquals(context.packageManager.getPackageInfo(pkg,0).versionName,info.versionName)
        assertTrue(info.applicationInfo!!.flags and android.content.pm.ApplicationInfo.FLAG_USES_CLEARTEXT_TRAFFIC != 0)
        // Every server setting of the copy names the embedded server, whatever host the original used.
        val settings=ApkPatch.configServers(selected.files)
        assertTrue(settings.isNotEmpty())
        ZipFile(result.files.first()).use { zip -> for(name in settings.keys) {
            val config=JSONObject(zip.getInputStream(zip.getEntry(name)).bufferedReader().use { it.readText() })
            for(key in GameEndpoints.serverKeys) if(config.has(key)) assertEquals("$name: $key","127.0.0.1:5557",config.getString(key))
        } }
    }
}
