// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/Rollback/BrawlControllerProfile.h"

#include <vector>

#include <gtest/gtest.h>

namespace Rollback
{
TEST(BrawlControllerProfile, EncodesBrawlKeyboardCharacters)
{
  EXPECT_EQ(EncodeBrawlTag("@()^;"), u"＠（）＾；");
  EXPECT_EQ(EncodeBrawlTag(":!?&%"), u"：！？＆％");
  EXPECT_EQ(EncodeBrawlTag(",./~"), u"，．／～");
  EXPECT_EQ(EncodeBrawlTag("Aaz09"), u"Ａａｚ０９");
  EXPECT_EQ(EncodeBrawlTag("'·£"), u"′・￡");
  EXPECT_EQ(EncodeBrawlTag("がぱヴ"), u"がぱヴ");
  EXPECT_EQ(EncodeBrawlTag("かなカナ"), u"かなカナ");
  EXPECT_EQ(EncodeBrawlTag("Œß€←"), u"Œß€←");
}

TEST(BrawlControllerProfile, RejectsCharactersAbsentFromBrawlsKeyboard)
{
  EXPECT_FALSE(EncodeBrawlTag("|").has_value());
  EXPECT_FALSE(EncodeBrawlTag("\\").has_value());
  EXPECT_FALSE(EncodeBrawlTag("[]{}").has_value());
  EXPECT_FALSE(EncodeBrawlTag("abcdef").has_value());
  EXPECT_FALSE(EncodeBrawlTag("😀").has_value());
  EXPECT_FALSE(EncodeBrawlTag("か\xCC\x99").has_value());
}

static BrawlControllerProfile MakeValidProfile()
{
  BrawlControllerProfile profile;
  profile.tag = *EncodeBrawlTag("Nyx");
  profile.controls[0] = 1;
  for (std::size_t i = 1; i < profile.controls.size(); ++i)
  {
    const std::size_t layout_index = i - 1;
    const bool flag_byte = layout_index == 11 || layout_index == 0x1F || layout_index == 0x2C;
    profile.controls[i] = flag_byte ? 0x80 : static_cast<u8>(layout_index % 0x0F);
  }
  return profile;
}

TEST(BrawlControllerProfile, ReplayMetadataRoundTrip)
{
  const BrawlControllerProfile first = MakeValidProfile();
  std::vector<BrawlControllerProfile> profiles{first, BrawlControllerProfile{}};

  const std::vector<u8> bytes = SerializeBrawlControllerProfiles(profiles);
  const auto decoded = DeserializeBrawlControllerProfiles(bytes);
  ASSERT_TRUE(decoded.has_value());
  ASSERT_EQ(decoded->size(), profiles.size());
  EXPECT_EQ((*decoded)[0].tag, profiles[0].tag);
  EXPECT_EQ((*decoded)[0].controls, profiles[0].controls);
  EXPECT_FALSE((*decoded)[1].Enabled());
}

TEST(BrawlControllerProfile, RejectsMalformedReplayMetadata)
{
  EXPECT_FALSE(DeserializeBrawlControllerProfiles({}).has_value());
  EXPECT_FALSE(DeserializeBrawlControllerProfiles(std::array<u8, 2>{5, 0}).has_value());
  EXPECT_FALSE(DeserializeBrawlControllerProfiles(std::array<u8, 2>{1, 6}).has_value());
}

TEST(BrawlControllerProfile, RejectsReplayProfilesTheGameCannotProduce)
{
  BrawlControllerProfile bad_layout = MakeValidProfile();
  bad_layout.controls[1] = 0xFF;
  EXPECT_FALSE(DeserializeBrawlControllerProfiles(
                   SerializeBrawlControllerProfiles(std::vector{bad_layout}))
                   .has_value());

  BrawlControllerProfile bad_rumble = MakeValidProfile();
  bad_rumble.controls[0] = 2;
  EXPECT_FALSE(DeserializeBrawlControllerProfiles(
                   SerializeBrawlControllerProfiles(std::vector{bad_rumble}))
                   .has_value());

  BrawlControllerProfile bad_tag = MakeValidProfile();
  bad_tag.tag = u"A";
  EXPECT_FALSE(DeserializeBrawlControllerProfiles(
                   SerializeBrawlControllerProfiles(std::vector{bad_tag}))
                   .has_value());
}
}  // namespace Rollback
