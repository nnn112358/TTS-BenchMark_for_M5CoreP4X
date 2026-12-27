// SPDX-License-Identifier: Apache-2.0
// M5Stack CoreP4X built-in Ethernet (IP101GRI RMII) + HTTP WAV/Benchmark Server
#pragma once

#include <string>

namespace corep4x {

// Initializes CoreP4X IP101GRI Ethernet (DHCP) and starts HTTP server on port 80.
bool net_http_begin();

// Returns current IPv4 address string (e.g. "192.168.x.x"), or "-" if link down / no IP yet.
std::string net_ip();

}  // namespace corep4x
