// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <SFML/Network/IpAddress.hpp>
#include <SFML/Network/Packet.hpp>
#include <SFML/Network/UdpSocket.hpp>
#include <fmt/format.h>
#include <gtest/gtest.h>
#include <picojson.h>

#include "Common/FileUtil.h"
#include "Common/SFMLHelper.h"
#include "Core/Boot/Boot.h"
#include "Core/NetPlayClient.h"
#include "Core/NetPlayProto.h"
#include "Core/NetPlayServer.h"
#include "Core/SyncIdentifier.h"
#include "UICommon/GameFile.h"
#include "UICommon/UICommon.h"

namespace
{
using namespace std::chrono_literals;

constexpr char MATCH_ID[] = "match";
constexpr char GUEST_ID[] = "guest-id";
constexpr char FINGERPRINT[] = "fingerprint";

// Remembers the errors a session would end with, and does nothing for everything else.
class FakeUI final : public NetPlay::NetPlayUI
{
public:
  std::optional<std::string> WaitForError(std::chrono::milliseconds timeout)
  {
    std::unique_lock lock(m_mutex);
    m_changed.wait_for(lock, timeout, [this] { return m_error.has_value(); });
    return m_error;
  }
  bool WaitForAbort(std::chrono::milliseconds timeout)
  {
    std::unique_lock lock(m_mutex);
    return m_changed.wait_for(lock, timeout, [this] { return m_aborted; });
  }

  void OnConnectionError(const std::string& message) override
  {
    std::lock_guard lock(m_mutex);
    if (!m_error)
      m_error = message;
    m_changed.notify_all();
  }
  void OnGameStartAborted() override
  {
    std::lock_guard lock(m_mutex);
    m_aborted = true;
    m_changed.notify_all();
  }

  void BootGame(const std::string&, std::unique_ptr<BootSessionData>) override {}
  void StopGame() override {}
  bool IsHosting() const override { return false; }
  void Update() override {}
  void AppendChat(const std::string&) override {}
  void OnMsgChangeGame(const NetPlay::SyncIdentifier&, const std::string&) override {}
  void OnMsgChangeGBARom(int, const NetPlay::GBAConfig&) override {}
  void OnMsgStartGame() override {}
  void OnMsgStopGame() override {}
  void OnMsgPowerButton() override {}
  void OnPlayerConnect(const std::string&) override {}
  void OnPlayerDisconnect(const std::string&) override {}
  void OnMinimumPadBufferChanged(u32) override {}
  void OnPlayerPadBufferChanged(u32) override {}
  void OnHostInputAuthorityChanged(bool) override {}
  void OnDesync(u32, const std::string&) override {}
  void OnConnectionLost() override {}
  void OnTraversalError(Common::TraversalClient::FailureReason) override {}
  void OnTraversalStateChanged(Common::TraversalClient::State) override {}
  void OnGolferChanged(bool, const std::string&) override {}
  void OnTtlDetermined(u8) override {}
  bool IsRecording() override { return false; }
  bool IsSpectator() override { return false; }
  std::shared_ptr<const UICommon::GameFile>
  FindGameFile(const NetPlay::SyncIdentifier&, NetPlay::SyncIdentifierComparison*) override
  {
    return nullptr;
  }
  std::string FindGBARomPath(const std::array<u8, 20>&, std::string_view, int) override
  {
    return {};
  }
  void ShowGameDigestDialog(const std::string&) override {}
  void SetGameDigestProgress(int, int) override {}
  void SetGameDigestResult(int, const std::string&) override {}
  void AbortGameDigest() override {}
  void OnIndexAdded(bool, std::string) override {}
  void OnIndexRefreshFailed(std::string) override {}
  void ShowChunkedProgressDialog(const std::string&, u64, std::span<const int>) override {}
  void HideChunkedProgressDialog() override {}
  void SetChunkedProgress(int, u64) override {}
  void SetHostWiiSyncData(std::vector<u64>, std::string) override {}

private:
  std::mutex m_mutex;
  std::condition_variable m_changed;
  std::optional<std::string> m_error;
  bool m_aborted = false;
};

// Stands in for the matchmaking server's rendezvous. Both seats carry the guest's ID, so there's no
// other peer to punch through to and the guest connects right away.
class FakeRendezvous
{
public:
  explicit FakeRendezvous(u16 host_port)
  {
    EXPECT_EQ(m_socket.bind(sf::Socket::AnyPort), sf::Socket::Status::Done);
    m_socket.setBlocking(false);
    m_thread = std::thread([this, host_port] { Run(host_port); });
  }
  ~FakeRendezvous()
  {
    m_running = false;
    m_thread.join();
  }
  std::string GetAddress() const { return fmt::format("127.0.0.1:{}", m_socket.getLocalPort()); }

private:
  void Run(u16 host_port)
  {
    picojson::array players;
    for (const double seat : {1.0, 2.0})
    {
      picojson::object player;
      player["player_id"] = picojson::value(GUEST_ID);
      player["seat"] = picojson::value(seat);
      player["endpoint"] = picojson::value(fmt::format("127.0.0.1:{}", host_port));
      players.emplace_back(player);
    }
    picojson::object manifest;
    manifest["type"] = picojson::value("manifest");
    manifest["match_id"] = picojson::value(MATCH_ID);
    manifest["players"] = picojson::value(players);
    const std::string reply = picojson::value(manifest).serialize();

    std::array<char, 2048> buffer;
    while (m_running)
    {
      std::size_t received = 0;
      std::optional<sf::IpAddress> sender;
      unsigned short port = 0;
      if (m_socket.receive(buffer.data(), buffer.size(), received, sender, port) ==
              sf::Socket::Status::Done &&
          sender)
      {
        (void)m_socket.send(reply.data(), reply.size(), *sender, port);
      }
      std::this_thread::sleep_for(5ms);
    }
  }

  sf::UdpSocket m_socket;
  std::atomic<bool> m_running = true;
  std::thread m_thread;
};

u16 FindFreePort()
{
  sf::UdpSocket socket;
  EXPECT_EQ(socket.bind(sf::Socket::AnyPort), sf::Socket::Status::Done);
  return socket.getLocalPort();
}

// An empty GCI folder. The guest can't find the game, so it can't confirm the save is its own.
sf::Packet MakeRejectedSave()
{
  sf::Packet packet;
  packet << NetPlay::MessageID::SyncSaveData << NetPlay::SyncSaveDataID::GCIData << true << u8{0};
  return packet;
}

// A memory card from a region that doesn't exist.
sf::Packet MakeBrokenSave()
{
  sf::Packet packet;
  packet << NetPlay::MessageID::SyncSaveData << NetPlay::SyncSaveDataID::RawData << true
         << std::string("nowhere") << s32{-1};
  return packet;
}

class ManagedSaveRejectionTest : public testing::Test
{
protected:
  ManagedSaveRejectionTest() : m_user_directory(File::CreateTempDir())
  {
    // Dolphin takes an empty path to mean the real user folder, and we don't want to
    // touch the saves or settings in it.
    if (m_user_directory.empty())
      return;

    UICommon::SetUserDirectory(m_user_directory);
    UICommon::Init();
  }
  ~ManagedSaveRejectionTest() override
  {
    // Nothing was set up, so there's nothing to shut down.
    if (m_user_directory.empty())
      return;

    m_guest.reset();
    m_host_client.reset();
    m_server.reset();
    UICommon::Shutdown();
    File::DeleteDirRecursively(m_user_directory);
  }

  void SetUp() override { ASSERT_FALSE(m_user_directory.empty()); }

  void StartManagedMatch()
  {
    const u16 port = FindFreePort();
    m_server = std::make_unique<NetPlay::NetPlayServer>(
        port, false, &m_host_ui, NetPlay::NetTraversalConfig{},
        NetPlay::ManagedNetPlayHostConfig{MATCH_ID, {"", "host-id", GUEST_ID}, FINGERPRINT});
    ASSERT_TRUE(m_server->is_connected);

    const FakeRendezvous rendezvous(port);
    NetPlay::ManagedNetPlayConfig config;
    config.rendezvous_address = rendezvous.GetAddress();
    config.match_id = MATCH_ID;
    config.player_id = GUEST_ID;
    config.session_fingerprint = FINGERPRINT;
    config.seat = 2;
    config.player_count = 2;
    // The server is in this process and already reads the socket the rendezvous uses. This tells
    // the guest not to read it as well.
    config.coordinator = true;
    m_guest = std::make_unique<NetPlay::NetPlayClient>("127.0.0.1", port, &m_guest_ui, "Guest",
                                                       NetPlay::NetTraversalConfig{}, &config);
    ASSERT_TRUE(m_guest->IsConnected()) << m_guest_ui.WaitForError(0ms).value_or("no error");
  }

  void StartRegularNetPlay()
  {
    const u16 port = FindFreePort();
    m_server = std::make_unique<NetPlay::NetPlayServer>(port, false, &m_host_ui,
                                                        NetPlay::NetTraversalConfig{});
    ASSERT_TRUE(m_server->is_connected);
    m_host_client = std::make_unique<NetPlay::NetPlayClient>("127.0.0.1", port, &m_host_ui, "Host",
                                                             NetPlay::NetTraversalConfig{});
    ASSERT_TRUE(m_host_client->IsConnected());
    m_guest = std::make_unique<NetPlay::NetPlayClient>("127.0.0.1", port, &m_guest_ui, "Guest",
                                                       NetPlay::NetTraversalConfig{});
    ASSERT_TRUE(m_guest->IsConnected());
  }

  std::string m_user_directory;
  FakeUI m_host_ui;
  FakeUI m_guest_ui;
  std::unique_ptr<NetPlay::NetPlayServer> m_server;
  std::unique_ptr<NetPlay::NetPlayClient> m_host_client;
  std::unique_ptr<NetPlay::NetPlayClient> m_guest;
};
}  // namespace

TEST_F(ManagedSaveRejectionTest, RejectedSaveEndsTheMatchForBothPlayers)
{
  StartManagedMatch();
  if (HasFatalFailure())
    return;
  m_server->SendAsyncToClients(MakeRejectedSave());

  const auto guest_error = m_guest_ui.WaitForError(5s);
  ASSERT_TRUE(guest_error);
  EXPECT_NE(guest_error->find("Your memory card save doesn't match"), std::string::npos)
      << *guest_error;

  // The guest's session closes as soon as it fails, and the host still has to hear about it.
  m_guest.reset();
  const auto host_error = m_host_ui.WaitForError(5s);
  ASSERT_TRUE(host_error);
  EXPECT_NE(host_error->find("Guest's save doesn't match yours"), std::string::npos) << *host_error;
}

TEST_F(ManagedSaveRejectionTest, SaveThatCannotBeLoadedEndsTheMatchForBothPlayers)
{
  StartManagedMatch();
  if (HasFatalFailure())
    return;
  m_server->SendAsyncToClients(MakeBrokenSave());

  const auto guest_error = m_guest_ui.WaitForError(5s);
  ASSERT_TRUE(guest_error);
  EXPECT_NE(guest_error->find("couldn't load the save data"), std::string::npos) << *guest_error;
  EXPECT_TRUE(m_host_ui.WaitForError(5s));
}

TEST_F(ManagedSaveRejectionTest, RegularNetPlayStaysOpen)
{
  StartRegularNetPlay();
  if (HasFatalFailure())
    return;
  m_server->SendAsyncToClients(MakeBrokenSave());

  // The start is called off, but the lobby stays so the host can try again.
  EXPECT_TRUE(m_host_ui.WaitForAbort(5s));
  EXPECT_FALSE(m_host_ui.WaitForError(200ms));
  EXPECT_FALSE(m_guest_ui.WaitForError(0ms));
}
