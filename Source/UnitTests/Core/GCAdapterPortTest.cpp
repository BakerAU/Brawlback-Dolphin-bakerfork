// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <optional>

#include <gtest/gtest.h>

#include "InputCommon/GCAdapterPort.h"
#include "InputCommon/GCPadStatus.h"

namespace GCAdapter
{
namespace
{
using Ports = std::array<bool, 4>;

constexpr Ports NOBODY{};

// Follows the port the way a match does, one adapter update at a time.
class Match
{
public:
  std::optional<int> Update(const Ports& connected, const Ports& pressing = NOBODY)
  {
    m_order.Update(connected);
    m_port = m_order.Choose(m_port, pressing);
    return m_port;
  }

  // What happens when the whole adapter is unplugged or reconnects.
  void ResetAdapter() { m_order = {}; }

private:
  PortOrder m_order;
  std::optional<int> m_port;
};
}  // namespace

TEST(GCAdapterPort, StartsWithTheOnlyControllerWhereverItIs)
{
  for (int port = 0; port < 4; ++port)
  {
    Ports connected{};
    connected[port] = true;
    EXPECT_EQ(Match{}.Update(connected), port);
  }
}

TEST(GCAdapterPort, StartsWithTheLowestPortWhenSeveralShowUpTogether)
{
  EXPECT_EQ(Match{}.Update({false, false, true, true}), 2);
}

TEST(GCAdapterPort, StartsWithTheOneThatWasPluggedInFirst)
{
  PortOrder order;
  order.Update({false, false, false, true});
  order.Update({true, false, false, true});
  EXPECT_EQ(order.Choose(std::nullopt, NOBODY), 3);
}

TEST(GCAdapterPort, HasNoPortUntilAControllerShowsUp)
{
  Match match;
  EXPECT_EQ(match.Update(NOBODY), std::nullopt);
  // Nobody was playing yet, so there's no need to press anything first.
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
}

TEST(GCAdapterPort, ASecondControllerDoesNotTakeOverEvenWhenPressed)
{
  Match match;
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, true}, {true, false, false, true}), 2);
}

TEST(GCAdapterPort, ADropoutDoesNotHandOverToAnIdleSpare)
{
  Match match;
  EXPECT_EQ(match.Update({true, false, false, false}), 0);
  EXPECT_EQ(match.Update({true, true, false, false}), 0);
  EXPECT_EQ(match.Update({false, true, false, false}), 0);
  EXPECT_EQ(match.Update({true, true, false, false}), 0);
  // Ours is back, so the spare can't take over anymore.
  EXPECT_EQ(match.Update({true, true, false, false}, {false, true, false, false}), 0);
}

TEST(GCAdapterPort, ASpareTakesOverOncePressedAndKeepsIt)
{
  Match match;
  EXPECT_EQ(match.Update({true, true, false, false}), 0);
  EXPECT_EQ(match.Update({false, true, false, false}), 0);
  EXPECT_EQ(match.Update({false, true, false, false}, {false, true, false, false}), 1);
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update({true, true, false, false}, {true, false, false, false}), 1);
}

TEST(GCAdapterPort, FollowsAControllerMovedToAnotherPortOncePressed)
{
  Match match;
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update(NOBODY), 1);
  EXPECT_EQ(match.Update({false, false, true, false}), 1);
  EXPECT_EQ(match.Update({false, false, true, false}, {false, false, true, false}), 2);
}

TEST(GCAdapterPort, TheOldestWinsWhenTwoArePressedTogether)
{
  Match match;
  EXPECT_EQ(match.Update({false, true, false, false}), 1);
  EXPECT_EQ(match.Update({false, true, false, true}), 1);
  EXPECT_EQ(match.Update({true, true, false, true}), 1);
  EXPECT_EQ(match.Update({true, false, false, true}, {true, false, false, true}), 3);
}

TEST(GCAdapterPort, IgnoresAPressOnAnEmptyPort)
{
  Match match;
  EXPECT_EQ(match.Update({true, false, false, false}), 0);
  EXPECT_EQ(match.Update(NOBODY, {false, true, false, false}), 0);
}

TEST(GCAdapterPort, KeepsOurPortWhenTheAdapterReconnects)
{
  Match match;
  EXPECT_EQ(match.Update({false, false, true, false}), 2);
  EXPECT_EQ(match.Update({true, false, true, false}), 2);
  match.ResetAdapter();
  EXPECT_EQ(match.Update({true, false, true, false}), 2);
}

TEST(GCAdapterPort, OnlyRealButtonsCountAsAPress)
{
  EXPECT_FALSE(IsPressingButton(0));
  // A controller gets this when it's plugged in, and an empty port gets the error one.
  EXPECT_FALSE(IsPressingButton(PAD_GET_ORIGIN));
  EXPECT_FALSE(IsPressingButton(PAD_ERR_STATUS));
  EXPECT_FALSE(IsPressingButton(PAD_USE_ORIGIN));
  for (const u16 button : {PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_UP,
                           PAD_TRIGGER_Z, PAD_TRIGGER_R, PAD_TRIGGER_L, PAD_BUTTON_A, PAD_BUTTON_B,
                           PAD_BUTTON_X, PAD_BUTTON_Y, PAD_BUTTON_START})
  {
    EXPECT_TRUE(IsPressingButton(button));
    EXPECT_TRUE(IsPressingButton(static_cast<u16>(button | PAD_GET_ORIGIN)));
  }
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
  EXPECT_EQ(GetRumblePort(0, true,
                          match.Update({false, false, false, true}, {false, false, false, true})),
            3);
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
