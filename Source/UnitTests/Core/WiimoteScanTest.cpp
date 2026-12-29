// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include "Core/HW/WiimoteReal/WiimoteReal.h"

namespace WiimoteReal
{
TEST(WiimoteScan, UntilConnectedStopsOnceARemoteIsConnected)
{
  constexpr auto mode = WiimoteScanMode::SCAN_UNTIL_CONNECTED;
  EXPECT_TRUE(ShouldSearchForWiimotes(mode, 0, false));
  EXPECT_FALSE(ShouldSearchForWiimotes(mode, 0, true));
}

TEST(WiimoteScan, UntilConnectedKeepsLookingForOtherRealSlots)
{
  constexpr auto mode = WiimoteScanMode::SCAN_UNTIL_CONNECTED;
  EXPECT_TRUE(ShouldSearchForWiimotes(mode, 1, true));
}

TEST(WiimoteScan, OtherModesDoNotCareWhatIsConnected)
{
  for (const bool connected : {true, false})
  {
    EXPECT_TRUE(ShouldSearchForWiimotes(WiimoteScanMode::CONTINUOUSLY_SCAN, 0, connected));
    EXPECT_TRUE(ShouldSearchForWiimotes(WiimoteScanMode::SCAN_ONCE, 0, connected));
    EXPECT_FALSE(ShouldSearchForWiimotes(WiimoteScanMode::DO_NOT_SCAN, 1, connected));
  }
}
}  // namespace WiimoteReal
