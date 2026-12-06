#pragma once

#include <atomic>
#include "esp_netif.h"

namespace hotspot {
std::atomic<bool> online{false};
uint32_t lastCheck=0;
uint32_t advertisedDns=0;

bool offerDns(esp_netif_t *ap,esp_netif_dns_info_t &dns) {
    uint8_t option=0x02; // DHCP DNS offer bit, as used by the ESP-IDF softap_sta example.
    const esp_err_t stopped=esp_netif_dhcps_stop(ap);
    if(stopped!=ESP_OK && stopped!=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) return false;
    const bool configured=
        esp_netif_dhcps_option(ap,ESP_NETIF_OP_SET,ESP_NETIF_DOMAIN_NAME_SERVER,&option,sizeof option)==ESP_OK &&
        esp_netif_set_dns_info(ap,ESP_NETIF_DNS_MAIN,&dns)==ESP_OK;
    const esp_err_t started=esp_netif_dhcps_start(ap);
    return configured && (started==ESP_OK || started==ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED);
}

void tick(uint32_t now) {
    if(now-lastCheck<1000u) return;
    lastCheck=now;
    auto *ap=esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    auto *sta=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if(!ap || !sta) return;

    esp_netif_ip_info_t uplink{},local{};
    esp_netif_dns_info_t dns{};
    const bool hasRoute=WiFi.status()==WL_CONNECTED &&
        esp_netif_get_ip_info(sta,&uplink)==ESP_OK && uplink.ip.addr && uplink.gw.addr &&
        esp_netif_get_ip_info(ap,&local)==ESP_OK && local.ip.addr;
    // Both interfaces need distinct subnets for IPv4 forwarding.
    const bool distinctSubnets=hasRoute &&
        ((uplink.ip.addr^local.ip.addr)&uplink.netmask.addr&local.netmask.addr);
    const bool hasDns=distinctSubnets &&
        esp_netif_get_dns_info(sta,ESP_NETIF_DNS_MAIN,&dns)==ESP_OK &&
        dns.ip.type==ESP_IPADDR_TYPE_V4 && dns.ip.u_addr.ip4.addr;
    if(!hasDns) {
        if(online.load() && esp_netif_napt_disable(ap)==ESP_OK) online.store(false);
        return;
    }
    if(dns.ip.u_addr.ip4.addr!=advertisedDns) {
        if(!offerDns(ap,dns)) return;
        advertisedDns=dns.ip.u_addr.ip4.addr;
    }
    if(!online.load()) online.store(esp_netif_napt_enable(ap)==ESP_OK);
}
} // namespace hotspot
