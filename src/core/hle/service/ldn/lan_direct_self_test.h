// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace Service::LDN {

/**
 * `JiNX --ldn-self-test`: the lan-direct LDN transport end to end on loopback addresses
 * 127.0.0.2-127.0.0.7 (Linux), no game and no network needed. Checks the wire format and its
 * garbage rejection, then several LANDiscovery consoles: two hosts of different games, scans
 * with filters, connect, version / passphrase / full / accept-policy refusals, advertise data,
 * Reject, Disconnect, a station and a host that vanish (timeouts), DestroyNetwork.
 * Prints one line per check. Returns 0 when all pass, 1 on a failure, 77 when skipped.
 */
int RunLanDirectSelfTest();

} // namespace Service::LDN
