// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <optional>

#include <gtest/gtest.h>

#include "InputCommon/GCAdapterPort.h"

namespace GCAdapter
{
namespace
{
// Follows the port the way a match does, one adapter update at a time.
class Match
{
public:
  int Update(const std::array<bool, 4>& connected)
  {
    m_order.Update(connected);
    m_port = m_order.GetFirst(m_port);
    return m_port;
  }

private:
  PortOrder m_order;
  int m_port = 0;
};
}  // namespace

TEST(GCAdapterPort, UsesTheOnlyControllerWhereverItIs)
{
  for (int port = 0; port < 4; ++port)
  {
    std::array<bool, 4> connected{};
    connected[port] = true;
    EXPECT_EQ(Match{}.Update(connected), port);
  }
}

TEST(GCAdapterPort, UsesTheLowestPortWhenSeveralShowUpTogether)
{
  EXPECT_EQ(Match{}.Update({false, false, true, true}), 2);
}

TEST(GCAdapterPort, ASecondControllerDoesNotTakeOver)
{
  Match match;
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, true}), 2);
}

TEST(GCAdapterPort, RemembersTheOrderFromBeforeTheMatch)
{
  PortOrder order;
  order.Update({false, false, false, true});
  order.Update({true, false, false, true});
  EXPECT_EQ(order.GetFirst(0), 3);
}

TEST(GCAdapterPort, FollowsAControllerMovedToAnotherPort)
{
  Match match;
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update({false, false, false, false}), 1);
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
}

TEST(GCAdapterPort, UnpluggingThenPluggingInTwoUsesTheFirstOne)
{
  Match match;
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update({false, false, false, false}), 1);
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
  EXPECT_EQ(match.Update({false, true, true, false}), 2);
}

TEST(GCAdapterPort, UnpluggingOursMovesToTheNextOldestNotTheLowestPort)
{
  Match match;
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update({false, true, false, true}), 1);
  EXPECT_EQ(match.Update({true, true, false, true}), 1);
  EXPECT_EQ(match.Update({true, false, false, true}), 3);
}

TEST(GCAdapterPort, AControllerThatDropsOutGoesToTheBackOfTheLine)
{
  Match match;
  EXPECT_EQ(match.Update({true, false, false, false}), 0);
  EXPECT_EQ(match.Update({true, false, true, false}), 0);
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, false, false}), 0);
}

TEST(GCAdapterPort, StaysPutWithNothingPluggedIn)
{
  EXPECT_EQ(PortOrder{}.GetFirst(0), 0);
  EXPECT_EQ(PortOrder{}.GetFirst(3), 3);
}

TEST(GCAdapterRumble, InAMatchGoesToThePortWeRead)
{
  for (int port = 0; port < 4; ++port)
    EXPECT_EQ(GetRumblePort(0, true, port), port);
}

TEST(GCAdapterRumble, InAMatchStillReachesUsWhenPlayerOneIsSomeoneElse)
{
  for (int port = 0; port < 4; ++port)
    EXPECT_EQ(GetRumblePort(0, false, port), port);
}

TEST(GCAdapterRumble, FollowsUsWhenOurControllerMoves)
{
  Match match;
  EXPECT_EQ(GetRumblePort(0, true, match.Update({true, false, false, false})), 0);
  EXPECT_EQ(GetRumblePort(0, true, match.Update({false, false, false, true})), 3);
}

TEST(GCAdapterRumble, InAMatchUsesThePhysicalPortsSetting)
{
  constexpr std::array<bool, 4> rumble_enabled{true, false, true, false};
  for (const bool player_one_uses_adapter : {true, false})
  {
    for (int port = 0; port < 4; ++port)
    {
      const std::optional<int> rumble_port = GetRumblePort(0, player_one_uses_adapter, port);
      ASSERT_TRUE(rumble_port);
      EXPECT_EQ(rumble_enabled[*rumble_port], port == 0 || port == 2);
    }
  }
}

TEST(GCAdapterRumble, InAMatchIgnoresOtherPads)
{
  EXPECT_EQ(GetRumblePort(1, true, 2), std::nullopt);
}

TEST(GCAdapterRumble, OfflineEachPortIsItsOwn)
{
  for (int port = 0; port < 4; ++port)
    EXPECT_EQ(GetRumblePort(port, true, std::nullopt), port);
  EXPECT_EQ(GetRumblePort(0, false, std::nullopt), std::nullopt);
}
}  // namespace GCAdapter
