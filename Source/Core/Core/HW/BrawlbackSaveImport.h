// Copyright 2026 Brawlback Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "Common/CommonTypes.h"

// Seeds a game config's save into this Dolphin user folder, which offline play and ordinary Dolphin
// launches share. Online play never reads this folder, so the save here is the player's to change.
namespace BrawlbackSaveImport
{
enum class SaveType
{
  GameCubeMemoryCard,
  WiiNand,
  WiiDataBin,
};

std::optional<SaveType> ParseSaveType(std::string_view type);

// A Wii disc's save lives under title 00010000, named by the first four bytes of its game ID.
std::optional<u64> WiiTitleIdForGameId(std::string_view game_id);

struct Result
{
  bool ok = false;
  std::string error;
  // This game already has a save in this user folder and `overwrite` was off. Nothing was changed.
  bool save_exists = false;
  // Save files copied into this user folder.
  size_t imported = 0;
  // Save files of this game that were in this user folder and were moved to the backup folder.
  size_t backed_up = 0;
};

// Replaces this game's save in the configured user folder with the one in `source`. Saves of other
// games are left alone. If this game already has a save, we only replace it when `overwrite` is on,
// and the previous save goes to `backup_directory` first.
Result ImportSave(SaveType type, const std::string& source, const std::string& game_id,
                  const std::string& backup_directory, bool overwrite);
}  // namespace BrawlbackSaveImport
