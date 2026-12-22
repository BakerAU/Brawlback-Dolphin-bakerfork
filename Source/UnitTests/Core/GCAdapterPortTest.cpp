// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include "InputCommon/GCAdapter.h"

namespace GCAdapter
{
TEST(GCAdapterPort, UsesTheOnlyControllerWhereverItIs)
{
  EXPECT_EQ(ChoosePort({true, false, false, false}, 0), 0);
  EXPECT_EQ(ChoosePort({false, true, false, false}, 0), 1);
  EXPECT_EQ(ChoosePort({false, false, false, true}, 0), 3);
}

TEST(GCAdapterPort, PicksTheFirstOfSeveral)
{
  EXPECT_EQ(ChoosePort({false, false, true, true}, 0), 2);
}

TEST(GCAdapterPort, ASecondControllerDoesNotTakeOver)
{
  EXPECT_EQ(ChoosePort({true, false, true, false}, 2), 2);
}

TEST(GCAdapterPort, MovesWhenOurControllerIsUnplugged)
{
  EXPECT_EQ(ChoosePort({false, true, false, false}, 2), 1);
}

TEST(GCAdapterPort, StaysPutWithNothingPluggedIn)
{
  EXPECT_EQ(ChoosePort({false, false, false, false}, 0), 0);
  EXPECT_EQ(ChoosePort({false, false, false, false}, 3), 3);
}
}  // namespace GCAdapter
