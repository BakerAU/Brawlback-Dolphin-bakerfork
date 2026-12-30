// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstddef>

#include <gtest/gtest.h>

#include "Common/CommonTypes.h"
#include "Common/MemArena.h"

// Check that views remain shared and use the correct offsets across a 128 MiB boundary.
class MemArenaDarwinTest : public ::testing::Test
{
protected:
  static constexpr size_t BOUNDARY_128_MIB = 128 * 1024 * 1024;
  // Arbitrary distinct bytes make the page offsets and subsequent writes distinguishable.
  static constexpr u8 BEFORE_BOUNDARY_VALUE = 0x12;
  static constexpr u8 AFTER_BOUNDARY_VALUE = 0x34;
  static constexpr u8 UPDATED_VALUE = 0x56;

  // Seed each side with a distinct value so the tests can check the mapping offsets.
  void SetUp() override
  {
    m_page_size = m_arena.GetPageSize();
    m_cross_boundary_offset = BOUNDARY_128_MIB - m_page_size;
    m_cross_boundary_size = 2 * m_page_size;
    m_arena.GrabSHMSegment(BOUNDARY_128_MIB + m_page_size, "memarena-test");

    // The view contains one page on each side of the 128 MiB boundary.
    m_cross_boundary_view =
        static_cast<u8*>(m_arena.CreateView(m_cross_boundary_offset, m_cross_boundary_size));
    ASSERT_NE(m_cross_boundary_view, nullptr);
    m_cross_boundary_view[0] = BEFORE_BOUNDARY_VALUE;
    m_cross_boundary_view[m_page_size] = AFTER_BOUNDARY_VALUE;
  }

  void TearDown() override
  {
    if (m_region)
      m_arena.ReleaseMemoryRegion();
    if (m_after_boundary_view)
      m_arena.ReleaseView(m_after_boundary_view, m_page_size);
    if (m_cross_boundary_view)
      m_arena.ReleaseView(m_cross_boundary_view, m_cross_boundary_size);
    m_arena.ReleaseSHMSegment();
  }

  Common::MemArena m_arena;
  size_t m_page_size = 0;
  size_t m_cross_boundary_offset = 0;
  size_t m_cross_boundary_size = 0;
  u8* m_cross_boundary_view = nullptr;
  u8* m_after_boundary_view = nullptr;
  u8* m_region = nullptr;
};

TEST_F(MemArenaDarwinTest, SharedViewUsesCorrectOffsetAcross128MiB)
{
  // A second view of the page after the boundary must select the matching bytes.
  m_after_boundary_view = static_cast<u8*>(m_arena.CreateView(BOUNDARY_128_MIB, m_page_size));
  ASSERT_NE(m_after_boundary_view, nullptr);
  EXPECT_EQ(m_after_boundary_view[0], AFTER_BOUNDARY_VALUE);
  EXPECT_NE(m_cross_boundary_view[0], m_after_boundary_view[0]);

  m_after_boundary_view[0] = UPDATED_VALUE;
  EXPECT_EQ(m_cross_boundary_view[m_page_size], UPDATED_VALUE);
}

TEST_F(MemArenaDarwinTest, FixedMappingSharesBothPagesAcross128MiB)
{
  m_region = m_arena.ReserveMemoryRegion(4 * m_page_size);
  ASSERT_NE(m_region, nullptr);
  u8* const fixed_view = m_region + m_page_size;
  void* const mapped_region =
      m_arena.MapInMemoryRegion(m_cross_boundary_offset, m_cross_boundary_size, fixed_view, true);
  ASSERT_EQ(mapped_region, fixed_view);

  // The fixed view must see the corresponding page on each side of the boundary.
  EXPECT_EQ(fixed_view[0], BEFORE_BOUNDARY_VALUE);
  EXPECT_EQ(fixed_view[m_page_size], AFTER_BOUNDARY_VALUE);
  fixed_view[0] = UPDATED_VALUE;
  EXPECT_EQ(m_cross_boundary_view[0], UPDATED_VALUE);
  fixed_view[m_page_size] = UPDATED_VALUE;
  EXPECT_EQ(m_cross_boundary_view[m_page_size], UPDATED_VALUE);
}
