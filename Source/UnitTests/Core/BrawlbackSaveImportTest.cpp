// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "Common/CommonPaths.h"
#include "Common/FileSearch.h"
#include "Common/FileUtil.h"
#include "Core/Config/MainSettings.h"
#include "Core/HW/BrawlbackSaveImport.h"
#include "Core/HW/EXI/EXI.h"
#include "Core/HW/GCMemcard/GCMemcard.h"
#include "Core/HW/Sram.h"
#include "DiscIO/Enums.h"
#include "UICommon/UICommon.h"

using BrawlbackSaveImport::ImportSave;
using BrawlbackSaveImport::SaveType;

namespace
{
Memcard::Savefile MakeSave(std::string_view game_id, std::string_view file_name, u8 marker)
{
  Memcard::Savefile save;
  std::copy_n(game_id.begin(), 4, save.dir_entry.m_gamecode.begin());
  std::copy_n(game_id.begin() + 4, 2, save.dir_entry.m_makercode.begin());
  save.dir_entry.m_filename.fill(0);
  std::copy(file_name.begin(), file_name.end(), save.dir_entry.m_filename.begin());
  save.dir_entry.m_block_count = 1;
  save.blocks.resize(1);
  save.blocks[0].m_block.fill(marker);
  return save;
}

Memcard::GCMemcard MakeCard(const std::string& path, const std::vector<Memcard::Savefile>& saves)
{
  auto card = Memcard::GCMemcard::Create(path, CardFlashId{}, Memcard::MBIT_SIZE_MEMORY_CARD_59,
                                         false, 0, 0, 0);
  EXPECT_TRUE(card.has_value());
  for (const Memcard::Savefile& save : saves)
    EXPECT_EQ(card->ImportFile(save), Memcard::GCMemcardImportFileRetVal::SUCCESS);
  EXPECT_TRUE(card->Save());
  return std::move(*card);
}

// The save of `game_id` on the card, as its first block's first byte, or nullopt if there is none.
std::optional<u8> SaveMarker(const Memcard::GCMemcard& card, std::string_view game_id)
{
  for (u8 index = 0; index < Memcard::DIRLEN; ++index)
  {
    const auto save = card.ExportFile(index);
    if (save && std::equal(save->dir_entry.m_gamecode.begin(), save->dir_entry.m_gamecode.end(),
                           game_id.begin()))
    {
      return save->blocks[0].m_block[0];
    }
  }
  return std::nullopt;
}

class BrawlbackSaveImportTest : public testing::Test
{
protected:
  void SetUp() override
  {
    m_user = File::CreateTempDir();
    ASSERT_FALSE(m_user.empty());
    UICommon::SetUserDirectory(m_user);
    m_backup = m_user + "/Backup";
  }

  void TearDown() override { File::DeleteDirRecursively(m_user); }

  std::string m_user;
  std::string m_backup;
};
}  // namespace

TEST(BrawlbackSaveImport, ParsesSaveTypes)
{
  EXPECT_EQ(BrawlbackSaveImport::ParseSaveType("gamecube_memory_card"),
            SaveType::GameCubeMemoryCard);
  EXPECT_EQ(BrawlbackSaveImport::ParseSaveType("wii_nand"), SaveType::WiiNand);
  EXPECT_EQ(BrawlbackSaveImport::ParseSaveType("wii_data_bin"), SaveType::WiiDataBin);
  EXPECT_FALSE(BrawlbackSaveImport::ParseSaveType("none"));
}

TEST(BrawlbackSaveImport, NamesTheWiiDiscTitle)
{
  EXPECT_EQ(BrawlbackSaveImport::WiiTitleIdForGameId("RNEPDA"), 0x00010000'524e4550u);
  EXPECT_EQ(BrawlbackSaveImport::WiiTitleIdForGameId("RSBE01"), 0x00010000'52534245u);
  EXPECT_FALSE(BrawlbackSaveImport::WiiTitleIdForGameId("RSB"));
}

TEST_F(BrawlbackSaveImportTest, ReplacesOnlyThisGamesSavesOnDolphinsCard)
{
  const std::string source = m_user + "/imported.raw";
  MakeCard(source, {MakeSave("GALE01", "smash", 0x11), MakeSave("GZLE01", "zelda", 0x22)});

  const std::string dolphin_card = Config::GetMemcardPath(
      ExpansionInterface::Slot::A, DiscIO::Region::NTSC_U, Memcard::MBIT_SIZE_MEMORY_CARD_2043);
  ASSERT_TRUE(File::CreateFullPath(dolphin_card));
  {
    auto card = Memcard::GCMemcard::Create(dolphin_card, CardFlashId{},
                                           Memcard::MBIT_SIZE_MEMORY_CARD_2043, false, 0, 0, 0);
    ASSERT_TRUE(card);
    ASSERT_EQ(card->ImportFile(MakeSave("GALE01", "smash", 0x33)),
              Memcard::GCMemcardImportFileRetVal::SUCCESS);
    ASSERT_EQ(card->ImportFile(MakeSave("GPOE8P", "pso", 0x44)),
              Memcard::GCMemcardImportFileRetVal::SUCCESS);
    ASSERT_TRUE(card->Save());
  }

  const auto result = ImportSave(SaveType::GameCubeMemoryCard, source, "GALE01", m_backup, true);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.imported, 1u);
  EXPECT_EQ(result.backed_up, 1u);

  auto [error, card] = Memcard::GCMemcard::Open(dolphin_card);
  ASSERT_TRUE(card && card->IsValid());
  EXPECT_EQ(SaveMarker(*card, "GALE01"), 0x11);
  EXPECT_EQ(SaveMarker(*card, "GPOE8P"), 0x44);
  EXPECT_FALSE(SaveMarker(*card, "GZLE01"));
  EXPECT_EQ(Common::DoFileSearch(m_backup, ".gci").size(), 1u);
}

TEST_F(BrawlbackSaveImportTest, LeavesAnExistingCardSaveAloneUntilToldToOverwrite)
{
  const std::string source = m_user + "/imported.raw";
  MakeCard(source, {MakeSave("GALE01", "smash", 0x11)});
  const std::string dolphin_card = Config::GetMemcardPath(
      ExpansionInterface::Slot::A, DiscIO::Region::NTSC_U, Memcard::MBIT_SIZE_MEMORY_CARD_2043);
  ASSERT_TRUE(File::CreateFullPath(dolphin_card));

  // Another game's save on the card isn't a reason to stop.
  MakeCard(dolphin_card, {MakeSave("GPOE8P", "pso", 0x44)});
  auto result = ImportSave(SaveType::GameCubeMemoryCard, source, "GALE01", m_backup, false);
  EXPECT_TRUE(result.ok) << result.error;
  EXPECT_FALSE(result.save_exists);

  MakeCard(dolphin_card, {MakeSave("GALE01", "smash", 0x33)});
  result = ImportSave(SaveType::GameCubeMemoryCard, source, "GALE01", m_backup, false);
  EXPECT_FALSE(result.ok);
  EXPECT_TRUE(result.save_exists);
  EXPECT_TRUE(result.error.empty());
  EXPECT_FALSE(File::Exists(m_backup));
  auto [error, card] = Memcard::GCMemcard::Open(dolphin_card);
  ASSERT_TRUE(card && card->IsValid());
  EXPECT_EQ(SaveMarker(*card, "GALE01"), 0x33);
}

TEST_F(BrawlbackSaveImportTest, LeavesAnExistingWiiSaveAloneUntilToldToOverwrite)
{
  const std::string source = m_user + "/save.bin";
  ASSERT_TRUE(File::WriteStringToFile(source, "a save"));
  const std::string banner =
      File::GetUserPath(D_WIIROOT_IDX) + "/title/00010000/524e4550/data/banner.bin";
  ASSERT_TRUE(File::CreateFullPath(banner));
  ASSERT_TRUE(File::WriteStringToFile(banner, "progress"));

  const auto result = ImportSave(SaveType::WiiDataBin, source, "RNEPDA", m_backup, false);
  EXPECT_FALSE(result.ok);
  EXPECT_TRUE(result.save_exists);
  EXPECT_FALSE(File::Exists(m_backup));
  std::string after;
  ASSERT_TRUE(File::ReadFileToString(banner, after));
  EXPECT_EQ(after, "progress");
}

TEST_F(BrawlbackSaveImportTest, CreatesDolphinsCardWhenThereIsNone)
{
  const std::string source = m_user + "/imported.raw";
  MakeCard(source, {MakeSave("GALE01", "smash", 0x11)});

  const auto result = ImportSave(SaveType::GameCubeMemoryCard, source, "GALE01", m_backup, true);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.backed_up, 0u);

  const std::string dolphin_card = Config::GetMemcardPath(
      ExpansionInterface::Slot::A, DiscIO::Region::NTSC_U, Memcard::MBIT_SIZE_MEMORY_CARD_2043);
  auto [error, card] = Memcard::GCMemcard::Open(dolphin_card);
  ASSERT_TRUE(card && card->IsValid());
  EXPECT_EQ(SaveMarker(*card, "GALE01"), 0x11);
}

TEST_F(BrawlbackSaveImportTest, RefusesACardWithoutThisGame)
{
  const std::string source = m_user + "/imported.raw";
  MakeCard(source, {MakeSave("GZLE01", "zelda", 0x22)});

  const auto result = ImportSave(SaveType::GameCubeMemoryCard, source, "GALE01", m_backup, true);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(File::Exists(Config::GetMemcardPath(ExpansionInterface::Slot::A,
                                                   DiscIO::Region::NTSC_U,
                                                   Memcard::MBIT_SIZE_MEMORY_CARD_2043)));
}

TEST_F(BrawlbackSaveImportTest, RefusesAWiiNandWithoutThisGame)
{
  const std::string source = m_user + "/OtherNand";
  ASSERT_TRUE(File::CreateFullPath(source + "/title/00010000/52534245/data/"));

  const auto result = ImportSave(SaveType::WiiNand, source, "RNEPDA", m_backup, true);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(File::Exists(m_backup));
}

TEST_F(BrawlbackSaveImportTest, RefusesMissingWiiSources)
{
  EXPECT_FALSE(
      ImportSave(SaveType::WiiDataBin, m_user + "/missing.bin", "RNEPDA", m_backup, true).ok);
  EXPECT_FALSE(ImportSave(SaveType::WiiNand, m_user + "/missing", "RNEPDA", m_backup, true).ok);
  EXPECT_FALSE(ImportSave(SaveType::WiiDataBin, m_user + "/missing.bin", "RN", m_backup, true).ok);
}
