package tv.localbox.vpn

import org.junit.Assert.*
import org.junit.Test

class LanNetworkTest {
    @Test fun onlyPrivateIpv4IsAdvertised() {
        for(ip in listOf("10.0.0.2","172.16.0.1","172.31.255.254","192.168.43.1")) assertTrue(ip,LanNetwork.privateV4(ip))
        for(ip in listOf("127.0.0.1","169.254.1.1","8.8.8.8","172.15.0.1","172.32.0.1","192.168.0.256","192.168.1","::1","")) assertFalse(ip,LanNetwork.privateV4(ip))
    }
    @Test fun vpnAndCellularAreExcludedEvenWithPrivateAddresses() {
        for(device in listOf("tun0","tap0","ppp0","rmnet_data0","pdp0","p2p0","v4-rmnet0","clat4","wg0","utun0","ipsec0","ccmni0","wwan0")) assertFalse(device,LanNetwork.eligible(device,"10.1.2.3"))
        assertTrue(LanNetwork.eligible("ap0","192.168.43.1"))
        assertTrue(LanNetwork.eligible("wlan0","192.168.1.2"))
    }
    @Test fun hotspotWinsUnlessAnAvailableLanWasChosen() {
        val choices=listOf(LanNetwork.Address("10.1.2.3","tun0"),LanNetwork.Address("192.168.1.2","wlan0"),LanNetwork.Address("192.168.43.1","ap0"))
        assertEquals("192.168.43.1",LanNetwork.selectedHost(choices,null))
        assertEquals("192.168.1.2",LanNetwork.selectedHost(choices,"192.168.1.2"))
        assertEquals("192.168.43.1",LanNetwork.selectedHost(choices,"10.1.2.3"))
        assertEquals("192.168.43.1",LanNetwork.selectedHost(choices,"192.168.99.1"))
        assertNull(LanNetwork.selectedHost(listOf(choices[0]),null))
    }
    @Test fun wifiQrEscapesDelimitersInCredentials() {
        assertEquals("WIFI:T:WPA;S:LocalBox;P:password;;",LanNetwork.wifiQr("LocalBox","password"))
        assertEquals("WIFI:T:WPA;S:A\\;B\\:C;P:p\\,q\\\\r\\\";;",LanNetwork.wifiQr("A;B:C","p,q\\r\""))
    }
}
