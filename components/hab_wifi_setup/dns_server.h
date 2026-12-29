// Habitaculum (private): DNS server for setup mode's captive portal.
#pragma once

void hab_dns_server_start(const char *ip);  // answers every name with `ip`; starts once
