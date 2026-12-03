// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "Common/IniFile.h"
#include "Core/GeckoCodeConfig.h"

namespace
{
std::vector<Gecko::GeckoCode> LoadSingleCode(std::string title)
{
  Common::IniFile local_ini;
  local_ini.SetLines("Gecko", {std::move(title), "0404B140 38A00000"});
  return Gecko::LoadCodes(Common::IniFile{}, local_ini);
}
}  // namespace

TEST(GeckoCodeConfig, LoadsCanonicalManagedCodeTitle)
{
  const std::vector<Gecko::GeckoCode> codes =
      LoadSingleCode("$Preserve Tags In Replays [Brawlback]");

  ASSERT_EQ(codes.size(), 1);
  EXPECT_EQ(codes[0].name, "Preserve Tags In Replays");
  EXPECT_EQ(codes[0].creator, "Brawlback");
  ASSERT_EQ(codes[0].codes.size(), 1);
  EXPECT_EQ(codes[0].codes[0].address, 0x0404b140u);
  EXPECT_EQ(codes[0].codes[0].data, 0x38a00000u);
}

TEST(GeckoCodeConfig, LoadsLegacyBrawlbackManagedCodeTitle)
{
  const std::vector<Gecko::GeckoCode> codes =
      LoadSingleCode("$[Brawlback] Preserve Tags In Replays");

  ASSERT_EQ(codes.size(), 1);
  EXPECT_EQ(codes[0].name, "Preserve Tags In Replays");
  EXPECT_EQ(codes[0].creator, "Brawlback");
  ASSERT_EQ(codes[0].codes.size(), 1);
}

TEST(GeckoCodeConfig, LoadsLegacyManagedCodeTitleWithExplicitCreator)
{
  const std::vector<Gecko::GeckoCode> codes =
      LoadSingleCode("$[vBrawl] Disable Challenger Approaches [ds22]");

  ASSERT_EQ(codes.size(), 1);
  EXPECT_EQ(codes[0].name, "Disable Challenger Approaches");
  EXPECT_EQ(codes[0].creator, "ds22");
  ASSERT_EQ(codes[0].codes.size(), 1);
}

TEST(GeckoCodeConfig, LoadsNarutoRevolution3ManagedCodes)
{
  Common::IniFile local_ini;
  local_ini.SetLines("Gecko", {
                                    "$60 FPS + Widescreen",
                                    "04172020 60000000",
                                    "04172028 60000000",
                                    "04172078 60000000",
                                    "04172064 60000000",
                                    "04172084 380002c8",
                                    "041718f0 38000004",
                                    "0437ae20 00000002",
                                    "0437ae24 028001e0",
                                    "0437ae28 01e00028",
                                    "0437ae2c 00000280",
                                    "0437ae30 01e00000",
                                    "0437ae34 00000000",
                                    "0437ae50 06060000",
                                    "0437ae54 15161500",
                                    "0437ae58 00000000",
                                    "0437ae5c 00000008",
                                    "042837d8 48000020",
                                    "040000cc 00000000",
                                    "04171a84 60030000",
                                });

  const std::vector<Gecko::GeckoCode> codes =
      Gecko::LoadCodes(Common::IniFile{}, local_ini);
  ASSERT_EQ(codes.size(), 1);
  EXPECT_EQ(codes[0].name, "60 FPS + Widescreen");
  EXPECT_TRUE(codes[0].creator.empty());
  EXPECT_EQ(codes[0].codes.size(), 19);
}
