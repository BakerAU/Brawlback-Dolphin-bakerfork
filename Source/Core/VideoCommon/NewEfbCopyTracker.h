// Copyright 2026 BrawlbackTeam
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <utility>
#include <vector>

#include "Common/CommonTypes.h"

// Finds texture-only EFB copies to a target the frame before did not copy, such as a name tag
// Brawl draws once at match load. The fast rollback drain skips the commands of queued frames,
// which would lose such a copy for good, while a copy repeated every frame comes back next frame.
// Fed by the FIFO preprocessor (CPU thread), in command order. Reset and ResetClearCount may run
// on the GPU thread while the CPU thread waits on a blocking event; only ResetClearCount may run
// there while the preprocessor is running (after a console reset).
class NewEfbCopyTracker
{
public:
  // More targets in one frame are not remembered.
  static constexpr std::size_t MAX_COPIES_PER_FRAME = 256;

  void SetDestination(u32 address) { m_destination = address; }

  // A texture-only copy to the last destination, in the frame being preprocessed.
  void NoteCopy()
  {
    if (std::find(m_last_frame.begin(), m_last_frame.end(), m_destination) == m_last_frame.end())
      m_this_frame_has_new_copy = true;
    // Bounded for games that never end a frame with an XFB clear; a target left out only makes a
    // later copy to it count as new (the fast drain is held, never wrongly armed).
    if (m_this_frame.size() < MAX_COPIES_PER_FRAME)
      m_this_frame.push_back(m_destination);
  }

  // The frame ends with the preprocessed XFB clear number `frame_end`. Only a finished frame is
  // recorded, so a new copy in the next, unfinished frame cannot hide this one.
  void NoteFrameEnd(u64 frame_end)
  {
    // Relaxed: the value publishes no other data. The CPU thread writes and reads it; a reset from
    // the GPU thread that races with it only holds or arms one rollback right after a console
    // reset, like the XFB clear counters it follows.
    if (m_this_frame_has_new_copy)
      m_new_copy_frame_end.store(frame_end, std::memory_order_relaxed);
    m_this_frame_has_new_copy = false;
    std::swap(m_last_frame, m_this_frame);
    m_this_frame.clear();
  }

  // True while the latest finished frame with a new copy has not had its clear run on the GPU
  // thread. The GPU thread runs frames in order, so earlier ones have run once that one has.
  bool IsNewCopyQueued(u64 gpu_clears) const
  {
    return m_new_copy_frame_end.load(std::memory_order_relaxed) > gpu_clears;
  }

  // The XFB clear counters restart from 0. The copy lists stay: resimulated frames bypass the
  // preprocessor, so the next live frame is still compared with the last preprocessed one.
  void ResetClearCount() { m_new_copy_frame_end.store(0, std::memory_order_relaxed); }

  // The frame before is unknown (start, stop, savestate load): forget it too. Not thread-safe;
  // call only while the preprocessor is stopped.
  void Reset()
  {
    ResetClearCount();
    m_this_frame.clear();
    m_last_frame.clear();
    m_this_frame_has_new_copy = false;
  }

private:
  u32 m_destination = 0;
  bool m_this_frame_has_new_copy = false;
  std::vector<u32> m_this_frame;
  std::vector<u32> m_last_frame;
  std::atomic<u64> m_new_copy_frame_end{0};
};
