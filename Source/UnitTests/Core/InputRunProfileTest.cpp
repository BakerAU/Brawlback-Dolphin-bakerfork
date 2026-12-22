// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "Common/Config/Config.h"
#include "Common/FileUtil.h"
#include "Common/IniFile.h"
#include "Core/ConfigManager.h"
#include "Core/HW/GCPadEmu.h"
#include "InputCommon/ControllerEmu/ControllerEmu.h"
#include "InputCommon/InputConfig.h"
#include "UICommon/UICommon.h"

class InputRunProfileTest : public testing::Test
{
protected:
  InputRunProfileTest() : m_user_path(File::CreateTempDir())
  {
    UICommon::SetUserDirectory(m_user_path);
    Config::Init();
    SConfig::Init();
    File::CreateFullPath(File::GetUserPath(D_CONFIG_IDX));

    m_ini_path = File::GetUserPath(D_CONFIG_IDX) + "TestPad.ini";
    File::WriteStringToFile(m_ini_path, "[GCPad1]\nDevice = Test/0/Mine\nButtons/A = `Mine`\n"
                                        "[GCPad2]\nDevice = Test/0/Second\n");
    m_profile_path = m_user_path + "/profile.ini";
    File::WriteStringToFile(m_profile_path, "[Profile]\nButtons/A = `Shipped`\n");

    m_config = std::make_unique<InputConfig>("TestPad", "Pad", "GCPad", "Pad");
    m_config->CreateController<GCPad>(0);
    m_config->CreateController<GCPad>(1);
  }

  ~InputRunProfileTest() override
  {
    m_config.reset();
    SConfig::Shutdown();
    Config::Shutdown();
    File::DeleteDirRecursively(m_user_path);
  }

  std::string Device(int index) const
  {
    return m_config->GetController(index)->GetDefaultDevice().ToString();
  }

  std::string SavedInFile(const std::string& section, const std::string& key) const
  {
    Common::IniFile file;
    file.Load(m_ini_path);
    std::string value;
    file.GetOrCreateSection(section)->Get(key, &value);
    return value;
  }

  std::string InUse(const std::string& key) const
  {
    Common::IniFile::Section section("Profile");
    m_config->GetController(0)->SaveConfig(&section);
    std::string value;
    section.Get(key, &value);
    return value;
  }

  std::string m_user_path;
  std::string m_ini_path;
  std::string m_profile_path;
  std::unique_ptr<InputConfig> m_config;
};

TEST_F(InputRunProfileTest, ReplacesOneControllersMapping)
{
  ASSERT_TRUE(m_config->SetRunProfile(0, m_profile_path, "Test/0/Pad"));
  m_config->LoadConfig();

  EXPECT_EQ(InUse("Buttons/A"), "`Shipped`");
  EXPECT_EQ(Device(0), "Test/0/Pad");
  EXPECT_EQ(Device(1), "Test/0/Second");
}

TEST_F(InputRunProfileTest, KeepsThePlayersDeviceWhenNoneIsNamed)
{
  ASSERT_TRUE(m_config->SetRunProfile(0, m_profile_path));
  m_config->LoadConfig();

  EXPECT_EQ(Device(0), "Test/0/Mine");
}

// Dolphin loads and saves its controllers more than once per run, so this has to hold every time.
TEST_F(InputRunProfileTest, NeverEndsUpInThePlayersFile)
{
  ASSERT_TRUE(m_config->SetRunProfile(0, m_profile_path, "Test/0/Pad"));
  m_config->LoadConfig();
  m_config->SaveConfig();
  m_config->LoadConfig();
  m_config->SaveConfig();

  EXPECT_EQ(SavedInFile("GCPad1", "Device"), "Test/0/Mine");
  EXPECT_EQ(SavedInFile("GCPad1", "Buttons/A"), "`Mine`");
  EXPECT_EQ(InUse("Buttons/A"), "`Shipped`");
}

TEST_F(InputRunProfileTest, RefusesAProfileThatIsNotThere)
{
  EXPECT_FALSE(m_config->SetRunProfile(0, m_user_path + "/missing.ini"));
  m_config->LoadConfig();

  EXPECT_EQ(InUse("Buttons/A"), "`Mine`");
}
