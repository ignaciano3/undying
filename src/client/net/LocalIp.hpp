#pragma once

#include <cstdint>
#include <string>

namespace undying::client {

/// True when `host_order_ipv4` is a routable non-loopback, non-link-local,
/// non-multicast IPv4 address suitable for advertising on a LAN.
bool is_usable_lan_ipv4(std::uint32_t host_order_ipv4) noexcept;

/// True when `host_order_ipv4` belongs to an RFC 1918 private LAN range
/// (10.0.0.0/8, 172.16.0.0/12, or 192.168.0.0/16).
bool is_private_lan_ipv4(std::uint32_t host_order_ipv4) noexcept;

/// Detects the machine's primary local LAN IPv4 address as a dotted-quad string.
/// Returns an empty string if no usable interface is found.
std::string detect_local_lan_ipv4();

} // namespace undying::client
