// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "Common/CommonTypes.h"

namespace GCAdapter
{
// Remembers the order controllers were plugged in. Online players only have one controller, and we
// read whichever has been plugged in the longest.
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

  // Stays on current_port if nothing is plugged in.
  constexpr int GetFirst(int current_port) const
  {
    int first = current_port;
    u64 first_plugged_in_at = 0;
    for (std::size_t port = 0; port < m_plugged_in_at.size(); ++port)
    {
      const u64 plugged_in_at = m_plugged_in_at[port];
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
