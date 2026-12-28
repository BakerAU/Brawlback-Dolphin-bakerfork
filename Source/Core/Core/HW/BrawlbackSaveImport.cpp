// Copyright 2026 Brawlback Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/HW/BrawlbackSaveImport.h"

#include <algorithm>
#include <memory>
#include <variant>
#include <vector>

#include <fmt/format.h>

#include "Common/CommonPaths.h"
#include "Common/FileSearch.h"
#include "Common/FileUtil.h"
#include "Common/NandPaths.h"
#include "Common/Timer.h"
#include "Core/Config/MainSettings.h"
#include "Core/HW/EXI/EXI.h"
#include "Core/HW/EXI/EXI_Device.h"
#include "Core/HW/EXI/EXI_DeviceIPL.h"
#include "Core/HW/GCMemcard/GCMemcard.h"
#include "Core/HW/GCMemcard/GCMemcardUtils.h"
#include "Core/HW/WiiSave.h"
#include "Core/IOS/FS/FileSystem.h"
#include "Core/IOS/FS/HostBackend/FS.h"
#include "Core/IOS/IOS.h"
#include "Core/IOS/Uids.h"
#include "DiscIO/Enums.h"

namespace BrawlbackSaveImport
{
namespace FS = IOS::HLE::FS;

namespace
{
Result Fail(std::string error)
{
  Result result;
  result.error = std::move(error);
  return result;
}

// The player already has a save here and hasn't agreed to lose it, so we don't change anything.
Result SaveExists()
{
  Result result;
  result.save_exists = true;
  return result;
}

bool HasWiiSave(FS::FileSystem* fs, u64 title_id)
{
  return fs->GetMetadata(IOS::PID_KERNEL, IOS::PID_KERNEL,
                         Common::GetTitleDataPath(title_id) + "/banner.bin")
      .has_value();
}

bool DolphinHasWiiSave(u64 title_id)
{
  return HasWiiSave(FS::MakeFileSystem(FS::Location::Configured).get(), title_id);
}

// Moves Dolphin's current save of this title into the backup folder as a data.bin, the format
// Dolphin's own Import Wii Save reads back.
bool BackUpWiiSave(u64 title_id, const std::string& backup_directory, size_t* backed_up)
{
  if (!DolphinHasWiiSave(title_id))
    return true;
  if (!File::CreateFullPath(backup_directory + DIR_SEP) ||
      WiiSave::Export(title_id, backup_directory) != WiiSave::CopyResult::Success)
  {
    return false;
  }
  ++*backed_up;
  return true;
}

Result ImportWiiDataBin(const std::string& source, u64 title_id,
                        const std::string& backup_directory, bool overwrite)
{
  if (!File::IsFile(source))
    return Fail("The Wii data.bin save is missing");
  if (!overwrite && DolphinHasWiiSave(title_id))
    return SaveExists();

  Result result;
  if (!BackUpWiiSave(title_id, backup_directory, &result.backed_up))
    return Fail("Dolphin's current save for this game could not be backed up");

  // ImportForNetplay reads the whole data.bin, and checks its title, before it erases anything.
  switch (WiiSave::ImportForNetplay(source, title_id))
  {
  case WiiSave::CopyResult::Success:
    result.ok = true;
    result.imported = 1;
    return result;
  case WiiSave::CopyResult::CorruptedSource:
    return Fail("The Wii data.bin save is invalid or belongs to another game");
  default:
    return Fail("The Wii data.bin save could not be written to Dolphin's NAND");
  }
}

Result ImportWiiNandTitle(const std::string& source, u64 title_id,
                          const std::string& backup_directory, bool overwrite)
{
  if (!File::IsDirectory(source))
    return Fail("The Wii NAND folder is missing");

  const auto source_fs = std::make_unique<FS::HostFileSystem>(source);
  if (!HasWiiSave(source_fs.get(), title_id))
    return Fail("The Wii NAND folder has no save for this game");
  if (!overwrite && DolphinHasWiiSave(title_id))
    return SaveExists();

  Result result;
  if (!BackUpWiiSave(title_id, backup_directory, &result.backed_up))
    return Fail("Dolphin's current save for this game could not be backed up");

  const auto dolphin_fs = FS::MakeFileSystem(FS::Location::Configured);
  // NandStorage reads the save owner from the title data directory, so it must exist first, as it
  // does when WiiRoot copies a save into a session NAND.
  dolphin_fs->CreateFullPath(IOS::PID_KERNEL, IOS::PID_KERNEL,
                             Common::GetTitleDataPath(title_id) + '/', 0,
                             {FS::Mode::ReadWrite, FS::Mode::ReadWrite, FS::Mode::ReadWrite});
  const auto from = WiiSave::MakeNandStorage(source_fs.get(), title_id);
  const auto to = WiiSave::MakeNandStorage(dolphin_fs.get(), title_id);
  if (WiiSave::Copy(from.get(), to.get()) != WiiSave::CopyResult::Success)
    return Fail("The Wii NAND folder's save could not be copied to Dolphin's NAND");

  result.ok = true;
  result.imported = 1;
  return result;
}

bool IsGameSave(const Memcard::DEntry& entry, std::string_view game_id)
{
  if (entry.m_gamecode == Memcard::DEntry::UNINITIALIZED_GAMECODE)
    return false;
  if (!std::equal(entry.m_gamecode.begin(), entry.m_gamecode.end(), game_id.begin()))
    return false;
  // A six-character ID also names the maker, which tells apart saves sharing a four-letter code.
  return game_id.size() < 6 ||
         std::equal(entry.m_makercode.begin(), entry.m_makercode.end(), game_id.begin() + 4);
}

u16 ConfiguredCardSizeMbits()
{
  const int size = Config::Get(Config::MAIN_MEMORY_CARD_SIZE);
  if (size >= 0 && size <= 4)
    return static_cast<u16>(Memcard::MBIT_SIZE_MEMORY_CARD_59 << size);
  return Memcard::MBIT_SIZE_MEMORY_CARD_2043;
}

bool BackUpGameCubeSave(const Memcard::Savefile& save, const std::string& backup_directory)
{
  if (!File::CreateFullPath(backup_directory + DIR_SEP))
    return false;
  const std::string path = backup_directory + DIR_SEP + Memcard::GenerateFilename(save.dir_entry) +
                           Memcard::GetDefaultExtension(Memcard::SavefileFormat::GCI);
  return Memcard::WriteSavefile(path, save, Memcard::SavefileFormat::GCI);
}

// A GCI folder holds one save per file. This game's files are backed up and replaced.
Result ImportIntoGciFolder(const std::vector<Memcard::Savefile>& saves, std::string_view game_id,
                           DiscIO::Region region, const std::string& backup_directory,
                           bool overwrite)
{
  const std::string folder = Config::GetGCIFolderPath(ExpansionInterface::Slot::A, region);
  if (!File::CreateFullPath(folder + DIR_SEP))
    return Fail("Dolphin's GameCube memory card folder could not be created");

  Result result;
  for (const std::string& path : Common::DoFileSearch(folder, ".gci", false))
  {
    const auto existing = Memcard::ReadSavefile(path);
    const auto* save = std::get_if<Memcard::Savefile>(&existing);
    if (!save || !IsGameSave(save->dir_entry, game_id))
      continue;
    if (!overwrite)
      return SaveExists();
    if (!BackUpGameCubeSave(*save, backup_directory))
      return Fail("Dolphin's current save for this game could not be backed up");
    if (!File::Delete(path))
      return Fail("Dolphin's current save for this game could not be replaced");
    ++result.backed_up;
  }

  for (const Memcard::Savefile& save : saves)
  {
    const std::string path = folder + DIR_SEP + Memcard::GenerateFilename(save.dir_entry) +
                             Memcard::GetDefaultExtension(Memcard::SavefileFormat::GCI);
    if (!Memcard::WriteSavefile(path, save, Memcard::SavefileFormat::GCI))
      return Fail("The GameCube save could not be written to Dolphin's memory card folder");
    ++result.imported;
  }
  result.ok = true;
  return result;
}

// A raw card holds every game's saves. Only this game's are backed up, removed and replaced.
Result ImportIntoRawCard(const std::vector<Memcard::Savefile>& saves, std::string_view game_id,
                         DiscIO::Region region, const std::string& backup_directory, bool overwrite)
{
  const u16 size_mbits = ConfiguredCardSizeMbits();
  const std::string path = Config::GetMemcardPath(ExpansionInterface::Slot::A, region, size_mbits);

  std::optional<Memcard::GCMemcard> card;
  if (File::Exists(path))
  {
    auto [error, opened] = Memcard::GCMemcard::Open(path);
    if (!opened || !opened->IsValid())
      return Fail("Dolphin's GameCube memory card could not be read");
    card = std::move(opened);
  }
  else
  {
    if (!File::CreateFullPath(path))
      return Fail("Dolphin's GameCube memory card could not be created");
    const u64 format_time =
        Common::Timer::GetLocalTimeSinceJan1970() - ExpansionInterface::CEXIIPL::GC_EPOCH;
    card = Memcard::GCMemcard::Create(path, CardFlashId{}, size_mbits,
                                      region == DiscIO::Region::NTSC_J, 0, 0, format_time);
    if (!card)
      return Fail("Dolphin's GameCube memory card could not be created");
  }

  Result result;
  for (u8 index = 0; index < Memcard::DIRLEN; ++index)
  {
    const std::optional<Memcard::DEntry> entry = card->GetDEntry(index);
    if (!entry || !IsGameSave(*entry, game_id))
      continue;
    if (!overwrite)
      return SaveExists();
    const std::optional<Memcard::Savefile> save = card->ExportFile(index);
    if (!save || !BackUpGameCubeSave(*save, backup_directory))
      return Fail("Dolphin's current save for this game could not be backed up");
    if (card->RemoveFile(index) != Memcard::GCMemcardRemoveFileRetVal::SUCCESS)
      return Fail("Dolphin's current save for this game could not be replaced");
    ++result.backed_up;
  }

  for (const Memcard::Savefile& save : saves)
  {
    switch (card->ImportFile(save))
    {
    case Memcard::GCMemcardImportFileRetVal::SUCCESS:
      ++result.imported;
      break;
    case Memcard::GCMemcardImportFileRetVal::OUTOFBLOCKS:
    case Memcard::GCMemcardImportFileRetVal::OUTOFDIRENTRIES:
      return Fail("Dolphin's GameCube memory card is full");
    default:
      return Fail("The GameCube save could not be written to Dolphin's memory card");
    }
  }

  // Nothing reaches the file until here, so a failure above leaves Dolphin's card as it was.
  if (!card->Save())
    return Fail("Dolphin's GameCube memory card could not be saved");
  result.ok = true;
  return result;
}

Result ImportGameCubeCard(const std::string& source, std::string_view game_id,
                          const std::string& backup_directory, bool overwrite)
{
  if (game_id.size() < 4)
    return Fail("The game ID is too short for a GameCube game");
  if (!File::IsFile(source))
    return Fail("The GameCube memory card is missing");

  auto [error, source_card] = Memcard::GCMemcard::Open(source);
  if (!source_card || !source_card->IsValid())
    return Fail("The GameCube memory card could not be read");

  std::vector<Memcard::Savefile> saves;
  for (u8 index = 0; index < Memcard::DIRLEN; ++index)
  {
    const std::optional<Memcard::DEntry> entry = source_card->GetDEntry(index);
    if (!entry || !IsGameSave(*entry, game_id))
      continue;
    std::optional<Memcard::Savefile> save = source_card->ExportFile(index);
    if (!save)
      return Fail("A save on the GameCube memory card could not be read");
    saves.emplace_back(std::move(*save));
  }
  if (saves.empty())
    return Fail("The GameCube memory card has no save for this game");

  const DiscIO::Region region = Config::ToGameCubeRegion(DiscIO::CountryCodeToRegion(
      static_cast<u8>(game_id[3]), DiscIO::Platform::GameCubeDisc));
  if (Config::Get(Config::GetInfoForEXIDevice(ExpansionInterface::Slot::A)) ==
      ExpansionInterface::EXIDeviceType::MemoryCardFolder)
  {
    return ImportIntoGciFolder(saves, game_id, region, backup_directory, overwrite);
  }
  return ImportIntoRawCard(saves, game_id, region, backup_directory, overwrite);
}
}  // namespace

std::optional<SaveType> ParseSaveType(std::string_view type)
{
  if (type == "gamecube_memory_card")
    return SaveType::GameCubeMemoryCard;
  if (type == "wii_nand")
    return SaveType::WiiNand;
  if (type == "wii_data_bin")
    return SaveType::WiiDataBin;
  return std::nullopt;
}

std::optional<u64> WiiTitleIdForGameId(std::string_view game_id)
{
  if (game_id.size() < 4)
    return std::nullopt;
  u64 title_id = 0x00010000'00000000;
  for (size_t i = 0; i < 4; ++i)
  {
    const auto byte = static_cast<u8>(game_id[i]);
    if (byte < 0x20 || byte > 0x7e)
      return std::nullopt;
    title_id |= static_cast<u64>(byte) << (8 * (3 - i));
  }
  return title_id;
}

Result ImportSave(SaveType type, const std::string& source, const std::string& game_id,
                  const std::string& backup_directory, bool overwrite)
{
  if (backup_directory.empty())
    return Fail("No backup folder was given");

  if (type == SaveType::GameCubeMemoryCard)
    return ImportGameCubeCard(source, game_id, backup_directory, overwrite);

  const std::optional<u64> title_id = WiiTitleIdForGameId(game_id);
  if (!title_id)
    return Fail("The game ID does not name a Wii disc");
  if (type == SaveType::WiiDataBin)
    return ImportWiiDataBin(source, *title_id, backup_directory, overwrite);
  return ImportWiiNandTitle(source, *title_id, backup_directory, overwrite);
}
}  // namespace BrawlbackSaveImport
