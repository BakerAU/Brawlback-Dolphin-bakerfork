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
// Fed by the FIFO preprocessor (CPU thread), in command order. Only ResetClearCount may run on
// another thread.
class NewEfbCopyTracker
{
public:
  void SetDestination(u32 address) { m_destination = address; }

  // A texture-only copy to the last destination, in the frame that ends with the preprocessed XFB
  // clear number `frame_end`.
  void NoteCopy(u64 frame_end)
  {
    if (std::find(m_last_frame.begin(), m_last_frame.end(), m_destination) == m_last_frame.end())
      m_new_copy_frame_end.store(frame_end, std::memory_order_relaxed);
    // Bounded for games that never end a frame with an XFB clear; a target left out only makes a
    // later copy to it count as new (the fast drain is held, never wrongly armed).
    if (m_this_frame.size() < MAX_COPIES_PER_FRAME)
      m_this_frame.push_back(m_destination);
  }

  void NoteFrameEnd()
  {
    std::swap(m_last_frame, m_this_frame);
    m_this_frame.clear();
  }

  // True while the frame holding the latest new copy is fully preprocessed (its clear counted in
  // `pp_clears`) but its clear has not run on the GPU thread yet.
  bool IsNewCopyQueued(u64 gpu_clears, u64 pp_clears) const
  {
    const u64 frame_end = m_new_copy_frame_end.load(std::memory_order_relaxed);
    return frame_end > gpu_clears && frame_end <= pp_clears;
  }

  // The XFB clear counters restart from 0.
  void ResetClearCount() { m_new_copy_frame_end.store(0, std::memory_order_relaxed); }

private:
  static constexpr std::size_t MAX_COPIES_PER_FRAME = 256;

  u32 m_destination = 0;
  std::vector<u32> m_this_frame;
  std::vector<u32> m_last_frame;
  std::atomic<u64> m_new_copy_frame_end{0};
};
