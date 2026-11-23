// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/Fifo.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>

#include "Common/Assert.h"
#include "Common/BlockingLoop.h"
#include "Common/ChunkFile.h"
#include "Common/Event.h"
#include "Common/FPURoundMode.h"
#include "Common/MemoryUtil.h"
#include "Common/MsgHandler.h"

#include "Core/Config/MainSettings.h"
#include "Core/ConfigManager.h"
#include "Core/CoreTiming.h"
#include "Core/HW/GPFifo.h"
#include "Core/HW/Memmap.h"
#include "Core/Host.h"
#include "Core/Rollback/Rollback.h"
#include "Core/System.h"

#include "VideoCommon/AsyncRequests.h"
#include "VideoCommon/CPMemory.h"
#include "VideoCommon/CommandProcessor.h"
#include "VideoCommon/DataReader.h"
#include "VideoCommon/FramebufferManager.h"
#include "VideoCommon/OpcodeDecoding.h"
#include "VideoCommon/VertexLoaderManager.h"
#include "VideoCommon/VertexManagerBase.h"
#include "VideoCommon/VideoBackendBase.h"
#include "VideoCommon/VideoState.h"

namespace Fifo
{
static constexpr int GPU_TIME_SLOT_SIZE = 1000;
static constexpr int ROLLBACK_GPU_TIME_SLOT_SIZE = 4000;

static int GetGpuTimeSlotSize()
{
  return Rollback::UseCoarseFifoTiming() ? ROLLBACK_GPU_TIME_SLOT_SIZE : GPU_TIME_SLOT_SIZE;
}

FifoManager::FifoManager(Core::System& system) : m_system{system}
{
}

FifoManager::~FifoManager() = default;

void FifoManager::RefreshConfig()
{
  m_config_sync_gpu = Config::Get(Config::MAIN_SYNC_GPU);
  m_config_sync_gpu_max_distance = Config::Get(Config::MAIN_SYNC_GPU_MAX_DISTANCE);
  m_config_sync_gpu_min_distance = Config::Get(Config::MAIN_SYNC_GPU_MIN_DISTANCE);
  m_config_sync_gpu_overclock = Config::Get(Config::MAIN_SYNC_GPU_OVERCLOCK);
}

void FifoManager::DoState(PointerWrap& p)
{
  if (p.IsReadMode())
  {
    CancelRollbackVideoCaptures();
    VideoCommon_ClearFifoDecodeSkipRender();
  }

  p.DoArray(m_video_buffer, FIFO_SIZE);
  u8* write_ptr = m_video_buffer_write_ptr;
  p.DoPointer(write_ptr, m_video_buffer);
  m_video_buffer_write_ptr = write_ptr;
  p.DoPointer(m_video_buffer_read_ptr, m_video_buffer);
  if (p.IsReadMode() && m_use_deterministic_gpu_thread)
  {
    // We're good and paused, right?
    m_video_buffer_seen_ptr = m_video_buffer_pp_read_ptr = m_video_buffer_read_ptr;
  }

  p.Do(m_sync_ticks);
  p.Do(m_syncing_suspended);
}

void FifoManager::DoStateRollbackCPU(PointerWrap& p)
{
  // Deterministic dual core: the CPU thread owns pp_read_ptr and write_ptr. Everything before
  // pp_read_ptr belongs to the video thread's part of the snapshot (captured once the video thread
  // executes up to pp_read_ptr), so only the un-preprocessed tail after pp_read_ptr is kept here.
  u32 tail = 0;
  if (!p.IsReadMode())
    tail = static_cast<u32>(m_video_buffer_write_ptr.load() - m_video_buffer_pp_read_ptr);
  p.Do(tail);
  if (p.IsReadMode())
  {
    if (tail > FIFO_SIZE)
    {
      p.SetVerifyMode();
      return;
    }
    // Applied by ApplyRollbackFifoState on the video thread. Resetting the pointers on the CPU
    // thread would race with the idle video thread's periodic 100 ms wakeup.
    m_rollback_fifo_tail.resize(tail);
    p.DoArray(m_rollback_fifo_tail.data(), tail);
    m_rollback_fifo_restore_pending = true;
  }
  else
  {
    p.DoArray(m_video_buffer_pp_read_ptr, tail);
  }
  p.Do(m_sync_ticks);
  p.Do(m_syncing_suspended);
}

void FifoManager::ApplyRollbackFifoState()
{
  if (!m_rollback_fifo_restore_pending)
    return;
  m_rollback_fifo_restore_pending = false;
  CancelRollbackVideoCaptures();
  VideoCommon_SetFifoDecodeSkipRender(VideoCommon_IsSkippingPresent());
  const std::size_t tail = m_rollback_fifo_tail.size();
  std::memcpy(m_video_buffer, m_rollback_fifo_tail.data(), tail);
  m_fifo_aux_write_ptr = m_fifo_aux_data;
  m_fifo_aux_read_ptr = m_fifo_aux_data;
  m_video_buffer_read_ptr = m_video_buffer;
  m_video_buffer_pp_read_ptr = m_video_buffer;
  m_video_buffer_write_ptr = m_video_buffer + tail;
  m_video_buffer_seen_ptr = m_video_buffer;
}

void FifoManager::PauseAndLock()
{
  // Deterministic dual core: SyncGPU's plain Wait does not pump UI messages. Yield to UI first to
  // avoid deadlocking on focus changes while the video thread is presenting.
  if (m_system.IsDualCoreMode() && m_use_deterministic_gpu_thread)
    m_gpu_mainloop.WaitYield(std::chrono::milliseconds(100), Host_YieldToUI);

  SyncGPU(SyncGPUReason::Other);
  EmulatorState(false);

  if (!m_system.IsDualCoreMode() || m_use_deterministic_gpu_thread)
    return;

  m_gpu_mainloop.WaitYield(std::chrono::milliseconds(100), Host_YieldToUI);
}

void FifoManager::RestoreState(const bool was_running)
{
  if (was_running)
    EmulatorState(true);
}

void FifoManager::Init()
{
  if (!m_config_callback_id)
    m_config_callback_id = Config::AddConfigChangedCallback([this] { RefreshConfig(); });
  RefreshConfig();

  // Padded so that SIMD overreads in the vertex loader are safe
  m_video_buffer = static_cast<u8*>(Common::AllocateMemoryPages(FIFO_SIZE + 4));
  ResetVideoBuffer();
  if (m_system.IsDualCoreMode())
    m_gpu_mainloop.Prepare();
  m_sync_ticks.store(0);
}

void FifoManager::Shutdown()
{
  if (m_gpu_mainloop.IsRunning())
    PanicAlertFmt("FIFO shutting down while active");

  CancelRollbackVideoCaptures();

  Common::FreeMemoryPages(m_video_buffer, FIFO_SIZE + 4);
  m_video_buffer = nullptr;
  m_video_buffer_write_ptr = nullptr;
  m_video_buffer_pp_read_ptr = nullptr;
  m_video_buffer_read_ptr = nullptr;
  m_video_buffer_seen_ptr = nullptr;
  m_fifo_aux_write_ptr = nullptr;
  m_fifo_aux_read_ptr = nullptr;

  if (m_config_callback_id)
  {
    Config::RemoveConfigChangedCallback(*m_config_callback_id);
    m_config_callback_id = std::nullopt;
  }
}

// May be executed from any thread, even the graphics thread.
// Created to allow for self shutdown.
void FifoManager::ExitGpuLoop()
{
  auto& command_processor = m_system.GetCommandProcessor();
  auto& fifo = command_processor.GetFifo();

  // This should break the wait loop in CPU thread
  fifo.bFF_GPReadEnable.store(0, std::memory_order_relaxed);
  FlushGpu();

  // Terminate GPU thread loop
  m_emu_running_state.Set();
  m_gpu_mainloop.Stop(Common::BlockingLoop::StopMode::NonBlock);
}

void FifoManager::EmulatorState(bool running)
{
  m_emu_running_state.Set(running);
  if (running)
    m_gpu_mainloop.Wakeup();
  else
    m_gpu_mainloop.AllowSleep();
}

void FifoManager::SyncGPU(SyncGPUReason reason, bool may_move_read_ptr)
{
  if (m_use_deterministic_gpu_thread)
  {
    if (m_rollback_video_captures_pending.load(std::memory_order_acquire) ||
        m_video_buffer_write_ptr.load(std::memory_order_acquire) >
            m_video_buffer_seen_ptr.load(std::memory_order_acquire))
    {
      m_gpu_mainloop.Wakeup();
    }
    m_gpu_mainloop.Wait();
    if (!m_gpu_mainloop.IsRunning())
      return;

    // Opportunistically reset FIFOs so we don't wrap around.
    if (may_move_read_ptr && m_fifo_aux_write_ptr != m_fifo_aux_read_ptr)
    {
      PanicAlertFmt("Aux FIFO not synced ({}, {})", fmt::ptr(m_fifo_aux_write_ptr),
                    fmt::ptr(m_fifo_aux_read_ptr));
    }

    memmove(m_fifo_aux_data, m_fifo_aux_read_ptr, m_fifo_aux_write_ptr - m_fifo_aux_read_ptr);
    m_fifo_aux_write_ptr -= (m_fifo_aux_read_ptr - m_fifo_aux_data);
    m_fifo_aux_read_ptr = m_fifo_aux_data;

    if (may_move_read_ptr)
    {
      u8* write_ptr = m_video_buffer_write_ptr;

      // Keep everything the GPU thread has not executed yet. Normally the Wait() above means it
      // has executed everything the CPU preprocessed (read_ptr == pp_read_ptr), but while paused
      // the GPU loop does nothing and Wait() returns anyway.
      u8* const keep_from = std::min(m_video_buffer_read_ptr, m_video_buffer_pp_read_ptr);
      const bool unexecuted = m_video_buffer_read_ptr < m_video_buffer_pp_read_ptr;
      const size_t size = write_ptr - keep_from;
      const size_t pp_offset = m_video_buffer_pp_read_ptr - keep_from;

      memmove(m_video_buffer, keep_from, size);
      {
        std::lock_guard lk(m_rollback_video_capture_mutex);
        for (RollbackVideoCapture& capture : m_rollback_video_captures)
          capture.position = m_video_buffer + (capture.position - keep_from);
      }
      // This change always decreases the pointers.  We write seen_ptr
      // after write_ptr here, and read it before in RunGpuLoop, so
      // 'write_ptr > seen_ptr' there cannot become spuriously true.
      m_video_buffer_write_ptr = write_ptr = m_video_buffer + size;
      m_video_buffer_pp_read_ptr = m_video_buffer + pp_offset;
      m_video_buffer_read_ptr = m_video_buffer;
      m_video_buffer_seen_ptr = unexecuted ? m_video_buffer : write_ptr;
    }
  }
}

void FifoManager::PushFifoAuxBuffer(const void* ptr, size_t size)
{
  if (size > (size_t)(m_fifo_aux_data + AUX_FIFO_SIZE - m_fifo_aux_write_ptr))
  {
    SyncGPU(SyncGPUReason::AuxSpace, /* may_move_read_ptr */ false);
    if (!m_gpu_mainloop.IsRunning())
    {
      // GPU is shutting down
      return;
    }
    if (size > (size_t)(m_fifo_aux_data + AUX_FIFO_SIZE - m_fifo_aux_write_ptr))
    {
      // That will sync us up to the last 32 bytes, so this short region
      // of FIFO would have to point to an absurdly large display list.
      PanicAlertFmt("Absurdly large aux buffer");
      return;
    }
  }
  if (ptr)
    memcpy(m_fifo_aux_write_ptr, ptr, size);
  else
    memset(m_fifo_aux_write_ptr, 0, size);
  m_fifo_aux_write_ptr += size;
}

void* FifoManager::PopFifoAuxBuffer(size_t size)
{
  void* ret = m_fifo_aux_read_ptr;
  m_fifo_aux_read_ptr += size;
  return ret;
}

// Description: RunGpuLoop() sends data through this function.
void FifoManager::ReadDataFromFifo(u32 read_ptr)
{
  if (GPFifo::GATHER_PIPE_SIZE >
      static_cast<size_t>(m_video_buffer + FIFO_SIZE - m_video_buffer_write_ptr))
  {
    const size_t existing_len = m_video_buffer_write_ptr - m_video_buffer_read_ptr;
    if (GPFifo::GATHER_PIPE_SIZE > static_cast<size_t>(FIFO_SIZE - existing_len))
    {
      PanicAlertFmt("FIFO out of bounds (existing {} + new {} > {})", existing_len,
                    GPFifo::GATHER_PIPE_SIZE, FIFO_SIZE);
      return;
    }
    memmove(m_video_buffer, m_video_buffer_read_ptr, existing_len);
    m_video_buffer_write_ptr = m_video_buffer + existing_len;
    m_video_buffer_read_ptr = m_video_buffer;
  }
  // Copy new video instructions to m_video_buffer for future use in rendering the new picture
  auto& memory = m_system.GetMemory();
  memory.CopyFromEmu(m_video_buffer_write_ptr, read_ptr, GPFifo::GATHER_PIPE_SIZE);
  m_video_buffer_write_ptr += GPFifo::GATHER_PIPE_SIZE;
}

// The deterministic_gpu_thread version.
void FifoManager::ReadDataFromFifoOnCPU(u32 read_ptr)
{
  u8* write_ptr = m_video_buffer_write_ptr;
  if (GPFifo::GATHER_PIPE_SIZE > static_cast<size_t>(m_video_buffer + FIFO_SIZE - write_ptr))
  {
    // We can't wrap around while the GPU is working on the data.
    // This should be very rare due to the reset in SyncGPU.
    SyncGPU(SyncGPUReason::Wraparound);
    if (!m_gpu_mainloop.IsRunning())
    {
      // GPU is shutting down, so the next asserts may fail
      return;
    }

    // While paused the GPU thread may not have run everything preprocessed yet; SyncGPU keeps that
    // data, so count it from read_ptr.
    if (m_video_buffer_pp_read_ptr < m_video_buffer_read_ptr)
    {
      PanicAlertFmt("Desynced read pointers");
      return;
    }
    write_ptr = m_video_buffer_write_ptr;
    const size_t existing_len = write_ptr - m_video_buffer_read_ptr;
    if (GPFifo::GATHER_PIPE_SIZE > static_cast<size_t>(FIFO_SIZE - existing_len))
    {
      PanicAlertFmt("FIFO out of bounds (existing {} + new {} > {})", existing_len,
                    GPFifo::GATHER_PIPE_SIZE, FIFO_SIZE);
      return;
    }
  }
  auto& memory = m_system.GetMemory();
  memory.CopyFromEmu(m_video_buffer_write_ptr, read_ptr, GPFifo::GATHER_PIPE_SIZE);
  m_video_buffer_pp_read_ptr = OpcodeDecoder::RunFifo<true>(
      DataReader(m_video_buffer_pp_read_ptr, write_ptr + GPFifo::GATHER_PIPE_SIZE), nullptr);
  // This would have to be locked if the GPU thread didn't spin.
  m_video_buffer_write_ptr = write_ptr + GPFifo::GATHER_PIPE_SIZE;
}

void FifoManager::ResetVideoBuffer()
{
  m_video_buffer_read_ptr = m_video_buffer;
  m_video_buffer_write_ptr = m_video_buffer;
  m_video_buffer_seen_ptr = m_video_buffer;
  m_video_buffer_pp_read_ptr = m_video_buffer;
  m_fifo_aux_write_ptr = m_fifo_aux_data;
  m_fifo_aux_read_ptr = m_fifo_aux_data;
}

// Description: Main FIFO update loop
// Purpose: Keep the Core HW updated about the CPU-GPU distance
void FifoManager::RunGpuLoop()
{
  m_gpu_mainloop.Run(
      [this] {
        // Run events from the CPU thread.
        AsyncRequests::GetInstance()->PullEvents();

        // Do nothing while paused
        if (!m_emu_running_state.IsSet())
          return;

        if (m_use_deterministic_gpu_thread)
        {
          // All the fifo/CP stuff is on the CPU.  We just need to run the opcode decoder.
          u8* seen_ptr = m_video_buffer_seen_ptr;
          u8* write_ptr = m_video_buffer_write_ptr;
          // Rollback snapshot captures and skip-render transitions at their exact command
          // positions. Any entry queued after loading write_ptr above is either at/before it (and
          // wait-free since write_ptr hasn't moved past pp_read_ptr) or handled on the next wakeup.
          if (m_rollback_video_captures_pending.load(std::memory_order_acquire))
            ProcessRollbackVideoCaptures(write_ptr);
          // See comment in SyncGPU
          if (write_ptr > seen_ptr)
          {
            m_video_buffer_read_ptr =
                OpcodeDecoder::RunFifo(DataReader(m_video_buffer_read_ptr, write_ptr), nullptr);
            m_video_buffer_seen_ptr = write_ptr;
          }
        }
        else
        {
          auto& command_processor = m_system.GetCommandProcessor();
          auto& fifo = command_processor.GetFifo();
          command_processor.SetCPStatusFromGPU();

          // check if we are able to run this buffer
          while (!command_processor.IsInterruptWaiting() &&
                 fifo.bFF_GPReadEnable.load(std::memory_order_relaxed) &&
                 fifo.CPReadWriteDistance.load(std::memory_order_relaxed) &&
                 !AtBreakpoint(m_system))
          {
            if (m_config_sync_gpu && m_sync_ticks.load() < m_config_sync_gpu_min_distance)
              break;

            u32 cyclesExecuted = 0;
            u32 readPtr = fifo.CPReadPointer.load(std::memory_order_relaxed);
            ReadDataFromFifo(readPtr);

            if (readPtr == fifo.CPEnd.load(std::memory_order_relaxed))
              readPtr = fifo.CPBase.load(std::memory_order_relaxed);
            else
              readPtr += GPFifo::GATHER_PIPE_SIZE;

            const s32 distance =
                static_cast<s32>(fifo.CPReadWriteDistance.load(std::memory_order_relaxed)) -
                GPFifo::GATHER_PIPE_SIZE;
            ASSERT_MSG(COMMANDPROCESSOR, distance >= 0,
                       "Negative fifo.CPReadWriteDistance = {} in FIFO Loop !\nThat can produce "
                       "instability in the game. Please report it.",
                       distance);

            u8* write_ptr = m_video_buffer_write_ptr;
            m_video_buffer_read_ptr = OpcodeDecoder::RunFifo(
                DataReader(m_video_buffer_read_ptr, write_ptr), &cyclesExecuted);

            fifo.CPReadPointer.store(readPtr, std::memory_order_relaxed);
            fifo.CPReadWriteDistance.fetch_sub(GPFifo::GATHER_PIPE_SIZE, std::memory_order_seq_cst);
            if ((write_ptr - m_video_buffer_read_ptr) == 0)
            {
              fifo.SafeCPReadPointer.store(fifo.CPReadPointer.load(std::memory_order_relaxed),
                                           std::memory_order_relaxed);
            }

            command_processor.SetCPStatusFromGPU();

            if (m_config_sync_gpu)
            {
              cyclesExecuted = (int)(cyclesExecuted / m_config_sync_gpu_overclock);
              int old = m_sync_ticks.fetch_sub(cyclesExecuted);
              if (old >= m_config_sync_gpu_max_distance &&
                  old - (int)cyclesExecuted < m_config_sync_gpu_max_distance)
              {
                m_sync_wakeup_event.Set();
              }
            }

            // This call is pretty important in DualCore mode and must be called in the FIFO Loop.
            // If we don't, s_swapRequested or s_efbAccessRequested won't be set to false
            // leading the CPU thread to wait in Video_OutputXFB or Video_AccessEFB thus slowing
            // things down.
            AsyncRequests::GetInstance()->PullEvents();
          }

          // fast skip remaining GPU time if fifo is empty
          if (m_sync_ticks.load() > 0)
          {
            int old = m_sync_ticks.exchange(0);
            if (old >= m_config_sync_gpu_max_distance)
              m_sync_wakeup_event.Set();
          }

          // The fifo is empty and it's unlikely we will get any more work in the near future.
          // Make sure VertexManager finishes drawing any primitives it has stored in it's buffer.
          g_vertex_manager->Flush();
          g_framebuffer_manager->RefreshPeekCache();
        }
      },
      100);
}

void FifoManager::FlushGpu()
{
  if (!m_system.IsDualCoreMode() || m_use_deterministic_gpu_thread)
    return;

  m_gpu_mainloop.Wait();
}

void FifoManager::WakeGpuThread()
{
  if (m_system.IsDualCoreMode())
    m_gpu_mainloop.Wakeup();
}

void FifoManager::GpuMaySleep()
{
  m_gpu_mainloop.AllowSleep();
}

bool AtBreakpoint(Core::System& system)
{
  auto& command_processor = system.GetCommandProcessor();
  const auto& fifo = command_processor.GetFifo();
  return fifo.bFF_BPEnable.load(std::memory_order_relaxed) &&
         (fifo.CPReadPointer.load(std::memory_order_relaxed) ==
          fifo.CPBreakpoint.load(std::memory_order_relaxed));
}

void FifoManager::RunGpu()
{
  const bool is_dual_core = m_system.IsDualCoreMode();

  // wake up GPU thread
  if (is_dual_core && !m_use_deterministic_gpu_thread)
  {
    m_gpu_mainloop.Wakeup();
  }

  // if the sync GPU callback is suspended, wake it up.
  if (!is_dual_core || m_use_deterministic_gpu_thread || m_config_sync_gpu)
  {
    if (m_syncing_suspended)
    {
      m_syncing_suspended = false;
      const int time_slot = GetGpuTimeSlotSize();
      m_system.GetCoreTiming().ScheduleEvent(time_slot, m_event_sync_gpu, time_slot);
    }
  }
}

void FifoManager::QueueRollbackVideoCapture(Common::MoveOnlyFunction<void(bool)> capture)
{
  {
    std::lock_guard lk(m_rollback_video_capture_mutex);
    m_rollback_video_captures.push_back(
        {m_video_buffer_pp_read_ptr, std::nullopt, std::move(capture)});
    m_rollback_video_captures_pending.store(true, std::memory_order_release);
  }
  m_gpu_mainloop.Wakeup();
}

void FifoManager::QueueRollbackSkipRender(bool skip_render)
{
  {
    std::lock_guard lk(m_rollback_video_capture_mutex);
    m_rollback_video_captures.push_back({m_video_buffer_pp_read_ptr, skip_render, {}});
    m_rollback_video_captures_pending.store(true, std::memory_order_release);
  }
  m_gpu_mainloop.Wakeup();
}

void FifoManager::WaitForGpuThreadIdle()
{
  if (m_rollback_video_captures_pending.load(std::memory_order_acquire) ||
      m_video_buffer_write_ptr.load(std::memory_order_acquire) >
          m_video_buffer_seen_ptr.load(std::memory_order_acquire))
  {
    m_gpu_mainloop.Wakeup();
  }
  m_gpu_mainloop.Wait();
}

void FifoManager::CancelRollbackVideoCaptures()
{
  std::deque<RollbackVideoCapture> cancelled;
  {
    std::lock_guard run_lk(m_rollback_video_capture_run_mutex);
    std::lock_guard lk(m_rollback_video_capture_mutex);
    cancelled.swap(m_rollback_video_captures);
    m_rollback_video_captures_pending.store(false, std::memory_order_release);
  }
  for (RollbackVideoCapture& capture : cancelled)
  {
    if (capture.capture)
      capture.capture(false);
  }
}

void FifoManager::ProcessRollbackVideoCaptures(const u8* write_ptr)
{
  while (true)
  {
    std::unique_lock run_lk(m_rollback_video_capture_run_mutex);
    RollbackVideoCapture capture;
    {
      std::lock_guard lk(m_rollback_video_capture_mutex);
      if (m_rollback_video_captures.empty())
      {
        m_rollback_video_captures_pending.store(false, std::memory_order_release);
        return;
      }
      // Positions are always written already by the time an entry is queued, but this iteration
      // may have read an older write_ptr; take it on the next wakeup.
      if (m_rollback_video_captures.front().position > write_ptr)
        return;
      capture = std::move(m_rollback_video_captures.front());
      m_rollback_video_captures.pop_front();
    }

    if (m_video_buffer_read_ptr < capture.position)
    {
      m_video_buffer_read_ptr =
          OpcodeDecoder::RunFifo(DataReader(m_video_buffer_read_ptr, capture.position), nullptr);
    }
    if (m_video_buffer_read_ptr != capture.position)
    {
      ERROR_LOG_FMT(VIDEO, "Video thread capture: stopped {} bytes from the capture position",
                    capture.position - m_video_buffer_read_ptr);
    }
    if (capture.capture)
    {
      g_vertex_manager->Flush();
      capture.capture(true);
    }
    if (capture.set_skip_render.has_value())
    {
      VideoCommon_SetFifoDecodeSkipRender(*capture.set_skip_render);
    }
  }
}

int FifoManager::RunGpuOnCpu(int ticks)
{
  const bool profile_resim =
      Rollback::IsResimulating() && Rollback::IsDetailedResimProfilingEnabled();
  const auto profile_start =
      profile_resim ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  auto& command_processor = m_system.GetCommandProcessor();
  auto& fifo = command_processor.GetFifo();
  bool reset_simd_state = false;
  int available_ticks = int(ticks * m_config_sync_gpu_overclock) + m_sync_ticks.load();
  while (fifo.bFF_GPReadEnable.load(std::memory_order_relaxed) &&
         fifo.CPReadWriteDistance.load(std::memory_order_relaxed) && !AtBreakpoint(m_system) &&
         available_ticks >= 0)
  {
    if (m_use_deterministic_gpu_thread)
    {
      ReadDataFromFifoOnCPU(fifo.CPReadPointer.load(std::memory_order_relaxed));
      m_gpu_mainloop.Wakeup();
    }
    else
    {
      if (!reset_simd_state)
      {
        Common::FPU::SaveSIMDState();
        Common::FPU::LoadDefaultSIMDState();
        reset_simd_state = true;
      }
      ReadDataFromFifo(fifo.CPReadPointer.load(std::memory_order_relaxed));
      u32 cycles = 0;
      u8* const write_ptr = m_video_buffer_write_ptr.load(std::memory_order_acquire);
      m_video_buffer_read_ptr =
          OpcodeDecoder::RunFifo(DataReader(m_video_buffer_read_ptr, write_ptr), &cycles);
      available_ticks -= cycles;
    }

    if (fifo.CPReadPointer.load(std::memory_order_relaxed) ==
        fifo.CPEnd.load(std::memory_order_relaxed))
    {
      fifo.CPReadPointer.store(fifo.CPBase.load(std::memory_order_relaxed),
                               std::memory_order_relaxed);
    }
    else
    {
      fifo.CPReadPointer.fetch_add(GPFifo::GATHER_PIPE_SIZE, std::memory_order_relaxed);
    }

    fifo.CPReadWriteDistance.fetch_sub(GPFifo::GATHER_PIPE_SIZE, std::memory_order_relaxed);
  }

  command_processor.SetCPStatusFromGPU();

  if (reset_simd_state)
  {
    Common::FPU::LoadSIMDState();
  }

  // Discard all available ticks as there is nothing to do any more.
  m_sync_ticks.store(std::min(available_ticks, 0));

  // If the GPU is idle, drop the handler.
  const int next = available_ticks >= 0 ? -1 : -available_ticks + GetGpuTimeSlotSize();

  if (profile_resim)
  {
    const auto elapsed = std::chrono::steady_clock::now() - profile_start;
    Rollback::RecordResimEvent(
        Rollback::ResimEventCategory::Fifo,
        static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
  }

  // A busy FIFO always waits at least for GPU_TIME_SLOT_SIZE cycles.
  return next;
}

void FifoManager::UpdateWantDeterminism(bool want)
{
  // We are paused (or not running at all yet), so
  // it should be safe to change this.
  bool gpu_thread = false;
  switch (Config::GetGPUDeterminismMode())
  {
  case Config::GPUDeterminismMode::Auto:
    gpu_thread = want;
    break;
  case Config::GPUDeterminismMode::Disabled:
    gpu_thread = false;
    break;
  case Config::GPUDeterminismMode::FakeCompletion:
    gpu_thread = true;
    break;
  }

  gpu_thread = gpu_thread && m_system.IsDualCoreMode();

  if (m_use_deterministic_gpu_thread != gpu_thread)
  {
    m_use_deterministic_gpu_thread = gpu_thread;
    if (gpu_thread)
    {
      // These haven't been updated in non-deterministic mode.
      m_video_buffer_seen_ptr = m_video_buffer_pp_read_ptr = m_video_buffer_read_ptr;
      CopyPreprocessCPStateFromMain();
      VertexLoaderManager::MarkAllDirty();
    }
  }
}

/* This function checks the emulated CPU - GPU distance and may wake up the GPU,
 * or block the CPU if required. It should be called by the CPU thread regularly.
 * @ticks The gone emulated CPU time.
 * @return A good time to call WaitForGpuThread() next.
 */
int FifoManager::WaitForGpuThread(int ticks)
{
  int old = m_sync_ticks.fetch_add(ticks);
  int now = old + ticks;

  // GPU is idle, so stop polling.
  if (old >= 0 && m_gpu_mainloop.IsDone())
    return -1;

  // Wakeup GPU
  if (old < m_config_sync_gpu_min_distance && now >= m_config_sync_gpu_min_distance)
    RunGpu();

  // If the GPU is still sleeping, wait for a longer time
  if (now < m_config_sync_gpu_min_distance)
    return GetGpuTimeSlotSize() + m_config_sync_gpu_min_distance - now;

  // Wait for GPU
  if (now >= m_config_sync_gpu_max_distance)
    m_sync_wakeup_event.Wait();

  return GetGpuTimeSlotSize();
}

void FifoManager::SyncGPUCallback(Core::System& system, u64 ticks, s64 cyclesLate)
{
  ticks += cyclesLate;
  int next = -1;

  auto& fifo = system.GetFifo();
  if (!system.IsDualCoreMode() || fifo.m_use_deterministic_gpu_thread)
  {
    next = fifo.RunGpuOnCpu(int(ticks));
  }
  else if (fifo.m_config_sync_gpu)
  {
    next = fifo.WaitForGpuThread(int(ticks));
  }

  fifo.m_syncing_suspended = next < 0;
  if (!fifo.m_syncing_suspended)
    system.GetCoreTiming().ScheduleEvent(next, fifo.m_event_sync_gpu, next);
}

void FifoManager::SyncGPUForRegisterAccess()
{
  SyncGPU(SyncGPUReason::Other);

  if (!m_system.IsDualCoreMode() || m_use_deterministic_gpu_thread)
    RunGpuOnCpu(GetGpuTimeSlotSize());
  else if (m_config_sync_gpu)
    WaitForGpuThread(GetGpuTimeSlotSize());
}

// Initialize GPU - CPU thread syncing, this gives us a deterministic way to start the GPU thread.
void FifoManager::Prepare()
{
  m_event_sync_gpu = m_system.GetCoreTiming().RegisterEvent("SyncGPUCallback", SyncGPUCallback);
  m_syncing_suspended = true;
}
}  // namespace Fifo
