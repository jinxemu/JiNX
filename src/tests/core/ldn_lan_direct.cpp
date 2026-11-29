// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "core/hle/service/ldn/lan_direct_self_test.h"

// The same run as `JiNX --ldn-self-test`: 0 = all passed, 77 = consoles skipped (no 127.0.0.2-7)
TEST_CASE("LDN lan-direct: wire format and five consoles on loopback", "[core][ldn]") {
    const int result = Service::LDN::RunLanDirectSelfTest();
    REQUIRE((result == 0 || result == 77));
}
