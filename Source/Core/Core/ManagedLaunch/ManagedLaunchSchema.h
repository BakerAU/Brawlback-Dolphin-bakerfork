// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <string>
#include <string_view>
#include <optional>
#include <utility>

#include <picojson.h>

namespace Core::ManagedLaunch
{
struct ValidationResult
{
  bool valid = false;
  std::string error;

  explicit operator bool() const { return valid; }
};

struct ParseResult;

class Ticket final
{
public:
  const picojson::object& GetFields() const { return m_fields; }
  std::array<std::string, 4> GetPlayerNames() const;

private:
  friend struct ParseResult;
  friend ParseResult ParseTicket(const picojson::value& root);
  explicit Ticket(picojson::object fields) : m_fields(std::move(fields)) {}

  picojson::object m_fields;
};

struct ParseResult
{
  std::optional<Ticket> ticket;
  std::string error;

  explicit operator bool() const { return ticket.has_value(); }
};

// Whether a ticket may ask for this renderer. Metal is only built on macOS, so other builds turn it
// down instead of quietly using something else. D3D and D3D12 stay allowed everywhere because older
// clients send "D3D" on a Mac and pass Metal on the command line, and Dolphin skips a renderer it
// doesn't have.
bool IsManagedVideoBackend(std::string_view video_backend);

ValidationResult ValidateTicket(const picojson::value& root);
ParseResult ParseTicket(const picojson::value& root);
std::string NormalizedSummary(const picojson::value& root);
std::string FormatTicketForLog(const picojson::value& root);
}  // namespace Core::ManagedLaunch
