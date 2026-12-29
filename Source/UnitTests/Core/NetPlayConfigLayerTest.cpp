// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>

#include <gtest/gtest.h>

#include "Common/Config/Config.h"
#include "Core/Config/MainSettings.h"
#include "Core/Config/WiimoteSettings.h"
#include "Core/ConfigLoaders/NetPlayConfigLoader.h"
#include "Core/HW/SI/SI.h"
#include "Core/HW/SI/SI_Device.h"
#include "Core/HW/Wiimote.h"
#include "Core/NetPlayProto.h"

class NetPlayConfigLayerTest : public testing::Test
{
protected:
  using Sources = std::array<WiimoteSource, MAX_BBMOTES>;
  using Devices = std::array<SerialInterface::SIDevices, SerialInterface::MAX_SI_CHANNELS>;

  static constexpr auto NONE = WiimoteSource::None;
  static constexpr auto EMULATED = WiimoteSource::Emulated;
  static constexpr auto REAL = WiimoteSource::Real;

  NetPlayConfigLayerTest() { Config::Init(); }
  ~NetPlayConfigLayerTest() override { Config::Shutdown(); }

  static NetPlay::NetSettings GameCubeInSeat1WiimoteInSeat2(int local_seat)
  {
    NetPlay::NetSettings settings{};
    settings.pad_map = {1, 0, 0, 0};
    settings.wiimote_map = {0, 2, 0, 0};
    settings.local_player_id = static_cast<NetPlay::PlayerId>(local_seat);
    return settings;
  }

  static Sources WiimoteSlots()
  {
    Sources sources;
    for (int i = 0; i < MAX_BBMOTES; ++i)
      sources[i] = Config::Get(Config::GetInfoForWiimoteSource(i));
    return sources;
  }

  static Devices Ports()
  {
    Devices devices;
    for (int i = 0; i < SerialInterface::MAX_SI_CHANNELS; ++i)
      devices[i] = Config::Get(Config::GetInfoForSIDevice(i));
    return devices;
  }
};

TEST_F(NetPlayConfigLayerTest, WiimoteSlotsComeFromTheMatchNotThisRun)
{
  // What a real Wii Remote player's PC sets up before the match boots.
  Config::SetCurrent(Config::WIIMOTE_1_SOURCE, EMULATED);
  Config::SetCurrent(Config::WIIMOTE_2_SOURCE, NONE);

  ConfigLoaders::AddNetPlayLayer(GameCubeInSeat1WiimoteInSeat2(2));

  EXPECT_EQ(WiimoteSlots(), (Sources{NONE, EMULATED, NONE, NONE, NONE}));
}

TEST_F(NetPlayConfigLayerTest, WiimoteSlotsIgnoreThePlayersOwnSetup)
{
  Config::SetCurrent(Config::WIIMOTE_1_SOURCE, REAL);
  Config::SetCurrent(Config::WIIMOTE_2_SOURCE, REAL);
  Config::SetCurrent(Config::WIIMOTE_3_SOURCE, REAL);
  Config::SetCurrent(Config::WIIMOTE_BB_SOURCE, REAL);

  ConfigLoaders::AddNetPlayLayer(GameCubeInSeat1WiimoteInSeat2(2));

  EXPECT_EQ(WiimoteSlots(), (Sources{NONE, EMULATED, NONE, NONE, NONE}));
}

TEST_F(NetPlayConfigLayerTest, GameCubePortsComeFromTheMatchNotThisRun)
{
  Config::SetCurrent(Config::GetInfoForSIDevice(0), SerialInterface::SIDEVICE_GC_CONTROLLER);
  NetPlay::NetSettings settings{};
  settings.pad_map = {0, 2, 0, 0};
  settings.wiimote_map = {1, 0, 0, 0};
  settings.local_player_id = 2;

  ConfigLoaders::AddNetPlayLayer(settings);

  EXPECT_EQ(Ports(),
            (Devices{SerialInterface::SIDEVICE_NONE, SerialInterface::SIDEVICE_GC_CONTROLLER,
                     SerialInterface::SIDEVICE_NONE, SerialInterface::SIDEVICE_NONE}));
}
