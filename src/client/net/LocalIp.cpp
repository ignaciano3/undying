#include "net/LocalIp.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace undying::client {

bool is_usable_lan_ipv4(std::uint32_t host_order_ipv4) noexcept {
    const std::uint8_t a = static_cast<std::uint8_t>((host_order_ipv4 >> 24) & 0xFFu);
    const std::uint8_t b = static_cast<std::uint8_t>((host_order_ipv4 >> 16) & 0xFFu);
    if (a == 0 || a == 127 || a >= 224) {
        return false;
    }
    if (a == 169 && b == 254) {
        return false;
    }
    return true;
}

bool is_private_lan_ipv4(std::uint32_t host_order_ipv4) noexcept {
    const std::uint8_t a = static_cast<std::uint8_t>((host_order_ipv4 >> 24) & 0xFFu);
    const std::uint8_t b = static_cast<std::uint8_t>((host_order_ipv4 >> 16) & 0xFFu);
    if (a == 10) {
        return true;
    }
    if (a == 172 && b >= 16 && b <= 31) {
        return true;
    }
    if (a == 192 && b == 168) {
        return true;
    }
    return false;
}

namespace {

std::string format_ipv4(const struct in_addr& addr) {
    char buf[INET_ADDRSTRLEN]{};
    if (inet_ntop(AF_INET, &addr, buf, sizeof(buf)) != nullptr) {
        return std::string(buf);
    }
    return {};
}

std::string detect_via_udp_route() {
#ifdef _WIN32
    const SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        return {};
    }
#else
    const int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        return {};
    }
#endif

    std::string result;
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(80);
    if (inet_pton(AF_INET, "1.1.1.1", &remote.sin_addr) == 1 &&
        connect(sock, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) == 0) {
        sockaddr_in local{};
        socklen_t local_len = sizeof(local);
        if (getsockname(sock, reinterpret_cast<sockaddr*>(&local), &local_len) == 0 &&
            local.sin_family == AF_INET) {
            const std::uint32_t ip_host = static_cast<std::uint32_t>(ntohl(local.sin_addr.s_addr));
            if (is_usable_lan_ipv4(ip_host)) {
                result = format_ipv4(local.sin_addr);
            }
        }
    }

#ifdef _WIN32
    closesocket(sock);
#else
    close(sock);
#endif
    return result;
}

std::string detect_via_interfaces() {
    std::string fallback;

#ifdef _WIN32
    char hostname[256]{};
    if (gethostname(hostname, sizeof(hostname)) != 0) {
        return {};
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;
    addrinfo* list = nullptr;
    if (getaddrinfo(hostname, nullptr, &hints, &list) != 0 || !list) {
        return {};
    }
    for (addrinfo* cur = list; cur != nullptr; cur = cur->ai_next) {
        if (cur->ai_family != AF_INET || !cur->ai_addr) {
            continue;
        }
        const auto* sin = reinterpret_cast<const sockaddr_in*>(cur->ai_addr);
        const std::uint32_t ip_host = static_cast<std::uint32_t>(ntohl(sin->sin_addr.s_addr));
        if (!is_usable_lan_ipv4(ip_host)) {
            continue;
        }
        const std::string text = format_ipv4(sin->sin_addr);
        if (text.empty()) {
            continue;
        }
        if (is_private_lan_ipv4(ip_host)) {
            freeaddrinfo(list);
            return text;
        }
        if (fallback.empty()) {
            fallback = text;
        }
    }
    freeaddrinfo(list);
#else
    ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) != 0 || !ifaddr) {
        return {};
    }
    for (ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) {
            continue;
        }
        const auto* sin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_addr);
        const std::uint32_t ip_host = static_cast<std::uint32_t>(ntohl(sin->sin_addr.s_addr));
        if (!is_usable_lan_ipv4(ip_host)) {
            continue;
        }
        const std::string text = format_ipv4(sin->sin_addr);
        if (text.empty()) {
            continue;
        }
        if (is_private_lan_ipv4(ip_host)) {
            freeifaddrs(ifaddr);
            return text;
        }
        if (fallback.empty()) {
            fallback = text;
        }
    }
    freeifaddrs(ifaddr);
#endif

    return fallback;
}

} // namespace

std::string detect_local_lan_ipv4() {
    if (std::string via_route = detect_via_udp_route(); !via_route.empty()) {
        return via_route;
    }
    return detect_via_interfaces();
}

} // namespace undying::client
