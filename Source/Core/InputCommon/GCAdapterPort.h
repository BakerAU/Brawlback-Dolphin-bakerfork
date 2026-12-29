// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "Common/CommonTypes.h"
#include "InputCommon/GCPadStatus.h"

namespace GCAdapter
{
// Whether a real button is down. The adapter code also puts status flags in the same bits, and
// those don't mean anybody touched the controller.
constexpr bool IsPressingButton(u16 buttons)
{
  constexpr u16 REAL_BUTTONS = PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT | PAD_BUTTON_DOWN |
                               PAD_BUTTON_UP | PAD_TRIGGER_Z | PAD_TRIGGER_R | PAD_TRIGGER_L |
                               PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y |
                               PAD_BUTTON_START;
  return (buttons & REAL_BUTTONS) != 0;
}

// Remembers the order controllers were plugged in, and picks the one to read for an online player,
// who only has one controller.
class PortOrder
{
public:
  // Controllers that show up in the same update count from the lowest port up.
  constexpr void Update(const std::array<bool, 4>& connected)
  {
    for (std::size_t port = 0; port < connected.size(); ++port)
    {
      if (!connected[port])
        m_plugged_in_at[port] = 0;
      else if (m_plugged_in_at[port] == 0)
        m_plugged_in_at[port] = ++m_counter;
    }
  }

  // At the start there's no current port, so we take whichever controller has been plugged in the
  // longest. After that we stay on that port. If its controller drops out, another one only takes
  // over once somebody presses a button on it, so a spare that's just sitting there can't take over
  // before ours comes back. Returns nullopt if there's nothing to read yet.
  constexpr std::optional<int> Choose(std::optional<int> current_port,
                                      const std::array<bool, 4>& pressing) const
  {
    if (current_port && m_plugged_in_at[*current_port] != 0)
      return current_port;

    std::optional<int> first = current_port;
    u64 first_plugged_in_at = 0;
    for (std::size_t port = 0; port < m_plugged_in_at.size(); ++port)
    {
      const u64 plugged_in_at = m_plugged_in_at[port];
      if (current_port && !pressing[port])
        continue;
      if (plugged_in_at != 0 && (first_plugged_in_at == 0 || plugged_in_at < first_plugged_in_at))
      {
        first = static_cast<int>(port);
        first_plugged_in_at = plugged_in_at;
      }
    }
    return first;
  }

private:
  // 0 means empty.
  std::array<u64, 4> m_plugged_in_at{};
  u64 m_counter = 0;
};

// The adapter port to rumble for a local pad, or nullopt if it isn't for the adapter. match_port is
// the adapter port we're reading in a match. pad_uses_adapter can't be trusted there because it
// describes in-game port 1, which might be someone else.
constexpr std::optional<int> GetRumblePort(int local_pad, bool pad_uses_adapter,
                                           std::optional<int> match_port)
{
  if (match_port && local_pad == 0)
    return match_port;
  if (!match_port && pad_uses_adapter)
    return local_pad;
  return std::nullopt;
}
}  // namespace GCAdapter
