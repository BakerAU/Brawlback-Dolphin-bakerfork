// Copyright 2026 Brawlback Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "Common/CommonTypes.h"
#include "Common/FileUtil.h"
#include "Core/CommonTitles.h"
#include "Core/Config/MainSettings.h"
#include "Core/Core.h"
#include "Core/HW/Memmap.h"
#include "Core/IOS/IOS.h"
#include "Core/IOS/SDIO/SDIOSlot0.h"
#include "Core/System.h"
#include "UICommon/UICommon.h"

namespace
{
constexpr u32 BLOCK_SIZE = 512;
constexpr u32 BLOCK_COUNT = 4;

// Where the request and its buffers go in emulated memory. The addresses are arbitrary.
constexpr u32 REQUEST = 0x00010000;
constexpr u32 VECTORS = 0x00010100;
constexpr u32 COMMAND = 0x00010200;
constexpr u32 RESPONSE = 0x00010300;
constexpr u32 DATA = 0x00011000;

constexpr u32 IOCTL_GETSTATUS = 0x0B;
constexpr u32 IOCTLV_SENDCMD = 0x07;
constexpr u32 READ_MULTIPLE_BLOCK = 0x12;
constexpr u32 WRITE_MULTIPLE_BLOCK = 0x19;

constexpr s32 RET_OK = 0;
constexpr s32 RET_LOCKED = -10;
constexpr u32 CARD_INSERTED = 0x1;
constexpr u32 CARD_LOCKED = 0x4;

class SDIOSlot0Test : public testing::Test
{
protected:
  SDIOSlot0Test()
      : m_user_directory(File::CreateTempDir()), m_system(Core::System::GetInstance()),
        m_memory(m_system.GetMemory())
  {
    // Dolphin takes an empty path to mean the real user folder, and we'd overwrite the SD
    // card in it.
    if (m_user_directory.empty())
      return;

    UICommon::SetUserDirectory(m_user_directory);
    UICommon::Init();
    Core::DeclareAsCPUThread();
    m_memory.Init();

    m_image = File::GetUserPath(F_WIISDCARDIMAGE_IDX);
    File::CreateFullPath(m_image);
    File::WriteStringToFile(m_image, std::string(BLOCK_SIZE * BLOCK_COUNT, 'a'));
    Config::SetCurrent(Config::MAIN_WII_SD_CARD, true);
    // Turned on so the tests show that this setting can't bring writes back.
    Config::SetCurrent(Config::MAIN_ALLOW_SD_WRITES, true);

    m_kernel = std::make_unique<IOS::HLE::EmulationKernel>(m_system, Titles::IOS(36));
    m_card = std::make_unique<IOS::HLE::SDIOSlot0Device>(*m_kernel, "/dev/sdio/slot0");
    m_card->Open(IOS::HLE::OpenRequest(m_system, REQUEST));
  }

  ~SDIOSlot0Test() override
  {
    // Nothing was set up, so there's nothing to shut down.
    if (m_user_directory.empty())
      return;

    m_card.reset();
    m_kernel.reset();
    m_memory.Shutdown();
    Core::UndeclareAsCPUThread();
    UICommon::Shutdown();
    File::DeleteDirRecursively(m_user_directory);
  }

  void SetUp() override { ASSERT_FALSE(m_user_directory.empty()); }

  // Runs a command on the first block of the card, with its data at DATA.
  s32 TransferFirstBlock(u32 command)
  {
    m_memory.Memset(COMMAND, 0, 0x24);
    m_memory.Write_U32(command, COMMAND);
    m_memory.Write_U32(1, COMMAND + 16);
    m_memory.Write_U32(BLOCK_SIZE, COMMAND + 20);
    m_memory.Write_U32(DATA, COMMAND + 24);
    m_memory.Write_U32(1, COMMAND + 28);

    const u32 vectors[] = {COMMAND, 0x24, DATA, BLOCK_SIZE, RESPONSE, 0x10};
    for (u32 i = 0; i < std::size(vectors); ++i)
      m_memory.Write_U32(vectors[i], VECTORS + i * 4);

    m_memory.Write_U32(IOCTLV_SENDCMD, REQUEST + 0x0c);
    m_memory.Write_U32(2, REQUEST + 0x10);
    m_memory.Write_U32(1, REQUEST + 0x14);
    m_memory.Write_U32(VECTORS, REQUEST + 0x18);
    return m_card->IOCtlV(IOS::HLE::IOCtlVRequest(m_system, REQUEST))->return_value;
  }

  std::string m_user_directory;
  std::string m_image;
  Core::System& m_system;
  Memory::MemoryManager& m_memory;
  std::unique_ptr<IOS::HLE::EmulationKernel> m_kernel;
  std::unique_ptr<IOS::HLE::SDIOSlot0Device> m_card;
};
}  // namespace

// If this fails after a merge from upstream, the merge turned SD card writes back on. See
// SDIOSlot0Device::OpenInternal for why they have to stay off.
TEST_F(SDIOSlot0Test, GamesCanReadTheCardButNeverWriteToIt)
{
  ASSERT_EQ(TransferFirstBlock(READ_MULTIPLE_BLOCK), RET_OK);
  EXPECT_EQ(m_memory.Read_U8(DATA), 'a');
  EXPECT_EQ(m_memory.Read_U8(DATA + BLOCK_SIZE - 1), 'a');

  m_memory.Memset(DATA, 'b', BLOCK_SIZE);
  EXPECT_EQ(TransferFirstBlock(WRITE_MULTIPLE_BLOCK), RET_LOCKED);

  // Closing the card first means a buffered write would be on disk by now.
  m_card->Close(0);
  std::string contents;
  ASSERT_TRUE(File::ReadFileToString(m_image, contents));
  EXPECT_EQ(contents, std::string(BLOCK_SIZE * BLOCK_COUNT, 'a'));
}

TEST_F(SDIOSlot0Test, GamesSeeALockedCard)
{
  m_memory.Write_U32(IOCTL_GETSTATUS, REQUEST + 0x0c);
  m_memory.Write_U32(RESPONSE, REQUEST + 0x18);
  m_memory.Write_U32(4, REQUEST + 0x1c);
  m_card->IOCtl(IOS::HLE::IOCtlRequest(m_system, REQUEST));

  const u32 status = m_memory.Read_U32(RESPONSE);
  EXPECT_TRUE(status & CARD_INSERTED);
  EXPECT_TRUE(status & CARD_LOCKED);
}
