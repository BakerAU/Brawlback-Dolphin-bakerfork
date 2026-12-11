// Copyright 2026 BrawlbackTeam
// SPDX-License-Identifier: GPL-2.0-or-later

#include <initializer_list>

#include <gtest/gtest.h>

#include "VideoCommon/NewEfbCopyTracker.h"

namespace
{
constexpr u32 SCREEN_COPY = 0x11329ee0;
constexpr u32 NAME_TAG = 0x0179f2e0;

void Copy(NewEfbCopyTracker& tracker, u32 address)
{
  tracker.SetDestination(address);
  tracker.NoteCopy();
}

// One frame as the preprocessor sees it: copies, then the XFB clear that ends the frame.
// `clears` is the preprocessed clear count, advanced by the clear.
void RunFrame(NewEfbCopyTracker& tracker, u64& clears, std::initializer_list<u32> copies)
{
  for (const u32 address : copies)
    Copy(tracker, address);
  tracker.NoteFrameEnd(++clears);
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
  EXPECT_FALSE(tracker.IsNewCopyQueued(1));
}

TEST(NewEfbCopyTracker, OneOffCopyIsQueuedUntilItsFrameRuns)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY, NAME_TAG});  // frame 3 draws the tag once
  RunFrame(tracker, clears, {SCREEN_COPY});

  EXPECT_TRUE(tracker.IsNewCopyQueued(1));
  EXPECT_TRUE(tracker.IsNewCopyQueued(2));
  EXPECT_FALSE(tracker.IsNewCopyQueued(3));  // frame 3's clear ran: the copy ran
}

TEST(NewEfbCopyTracker, CopyInTheUnfinishedFrameIsNotQueued)
{
  // The fast drain stops at the last preprocessed clear and draws what follows, so a copy after
  // that clear is never skipped.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  Copy(tracker, NAME_TAG);

  EXPECT_FALSE(tracker.IsNewCopyQueued(1));
}

TEST(NewEfbCopyTracker, NewCopyInTheUnfinishedFrameKeepsAQueuedOneQueued)
{
  // Frame 2 copies the tag; frame 3, not finished yet, makes a different new copy. Frame 2 is
  // still queued, so the tag copy must still count.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  RunFrame(tracker, clears, {SCREEN_COPY, NAME_TAG});
  Copy(tracker, SCREEN_COPY);
  Copy(tracker, 0x01800000);

  EXPECT_TRUE(tracker.IsNewCopyQueued(1));
}

TEST(NewEfbCopyTracker, ResetClearCountForgetsTheQueuedCopy)
{
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {NAME_TAG});
  RunFrame(tracker, clears, {});
  ASSERT_TRUE(tracker.IsNewCopyQueued(0));

  tracker.ResetClearCount();
  clears = 0;
  RunFrame(tracker, clears, {});
  EXPECT_FALSE(tracker.IsNewCopyQueued(0));
}

TEST(NewEfbCopyTracker, ResetClearCountKeepsTheFrameBefore)
{
  // After a rollback the next live frame is compared with the last preprocessed one.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});

  tracker.ResetClearCount();
  clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  EXPECT_FALSE(tracker.IsNewCopyQueued(0));
}

TEST(NewEfbCopyTracker, ResetForgetsTheFrameBefore)
{
  // After a savestate load the frame before is unknown, so every copy counts as new.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  Copy(tracker, NAME_TAG);  // a frame cut short by the load

  tracker.Reset();
  clears = 0;
  RunFrame(tracker, clears, {SCREEN_COPY});
  EXPECT_TRUE(tracker.IsNewCopyQueued(0));
  RunFrame(tracker, clears, {NAME_TAG});
  EXPECT_TRUE(tracker.IsNewCopyQueued(1));
}

TEST(NewEfbCopyTracker, TargetsPastTheFrameLimitCountAsNew)
{
  constexpr u32 limit = NewEfbCopyTracker::MAX_COPIES_PER_FRAME;
  constexpr u32 first = 0x01000000;
  // Frame 1 copies one target more than the limit; frame 2 copies `address` again.
  const auto frame_2_has_new_copy = [](u32 address) {
    NewEfbCopyTracker tracker;
    for (u32 i = 0; i <= limit; ++i)
      Copy(tracker, first + i * 0x20);
    tracker.NoteFrameEnd(1);
    Copy(tracker, address);
    tracker.NoteFrameEnd(2);
    return tracker.IsNewCopyQueued(1);
  };
  EXPECT_FALSE(frame_2_has_new_copy(first + (limit - 1) * 0x20));  // the last one remembered
  EXPECT_TRUE(frame_2_has_new_copy(first + limit * 0x20));         // the first one past the limit
}

TEST(NewEfbCopyTracker, TargetBackAfterAGapIsNewAgain)
{
  // A tag copied at one match load and again at the next one.
  NewEfbCopyTracker tracker;
  u64 clears = 0;
  RunFrame(tracker, clears, {NAME_TAG});
  RunFrame(tracker, clears, {});
  RunFrame(tracker, clears, {NAME_TAG});

  EXPECT_TRUE(tracker.IsNewCopyQueued(2));
}
