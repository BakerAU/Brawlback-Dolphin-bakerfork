// Copyright 2026 BrawlbackTeam
// SPDX-License-Identifier: GPL-2.0-or-later

#include <initializer_list>

#include <gtest/gtest.h>

#include "VideoCommon/NewEfbCopyTracker.h"

namespace
{
constexpr u32 SCREEN_COPY = 0x11329ee0;
constexpr u32 NAME_TAG = 0x0179f2e0;

// One frame as the preprocessor sees it: copies, then the XFB clear that ends the frame.
// `clears` is the preprocessed clear count, advanced by the clear.
void RunFrame(NewEfbCopyTracker& tracker, u64& clears, std::initializer_list<u32> copies)
{
  for (const u32 address : copies)
  {
    tracker.SetDestination(address);
    tracker.NoteCopy(clears + 1);
  }
  ++clears;
  tracker.NoteFrameEnd();
}
}  // namespace

TEST(NewEfbCopyTracker, CopyRepeatedEveryFrameIsNotNew)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});  // first frame: new
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY});

  // The GPU finished frame 1 only; frames 2 and 3 are queued with the repeated copy.
  EXPECT_FALSE(tracker.IsNewCopyQueued(1, clears));
}

TEST(NewEfbCopyTracker, OneOffCopyIsQueuedUntilItsFrameRuns)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY, NAME_TAG});  // frame 3 draws the tag once
  RunFrame(tracker, clears, {SCREEN_COPY});

  EXPECT_TRUE(tracker.IsNewCopyQueued(1, clears));
  EXPECT_TRUE(tracker.IsNewCopyQueued(2, clears));
  EXPECT_FALSE(tracker.IsNewCopyQueued(3, clears));  // frame 3's clear ran: the copy ran
}

TEST(NewEfbCopyTracker, CopyInTheUnfinishedFrameIsNotQueued)
{
  // The fast drain stops at the last preprocessed clear and draws what follows, so a copy after
  // that clear is never skipped.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  tracker.SetDestination(NAME_TAG);
  tracker.NoteCopy(clears + 1);

  EXPECT_FALSE(tracker.IsNewCopyQueued(0, clears));
}

TEST(NewEfbCopyTracker, ResetClearCountForgetsTheQueuedCopy)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {NAME_TAG});
  RunFrame(tracker, clears, {});
  ASSERT_TRUE(tracker.IsNewCopyQueued(0, clears));

  tracker.ResetClearCount();
  clears = 0;
  RunFrame(tracker, clears, {});
  EXPECT_FALSE(tracker.IsNewCopyQueued(0, clears));
}

TEST(NewEfbCopyTracker, TargetsPastTheFrameLimitCountAsNew)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  for (u32 i = 0; i < 300; ++i)
  {
    tracker.SetDestination(0x01000000 + i * 0x20);
    tracker.NoteCopy(clears + 1);
  }
  ++clears;
  tracker.NoteFrameEnd();

  RunFrame(tracker, clears, {0x01000000});  // remembered
  EXPECT_FALSE(tracker.IsNewCopyQueued(1, clears));
  RunFrame(tracker, clears, {0x01000000, 0x01000000 + 299 * 0x20});  // past the limit
  EXPECT_TRUE(tracker.IsNewCopyQueued(2, clears));
}

TEST(NewEfbCopyTracker, TargetBackAfterAGapIsNewAgain)
{
  // A tag copied at one match load and again at the next one.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {NAME_TAG});
  RunFrame(tracker, clears, {});
  RunFrame(tracker, clears, {NAME_TAG});

  EXPECT_TRUE(tracker.IsNewCopyQueued(2, clears));
}
