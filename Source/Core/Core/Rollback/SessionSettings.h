// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace NetPlay
{
struct NetSettings;
}

namespace Rollback
{
// Sets the emulation settings every rollback session runs with. CPUThread is deliberately
// preserved: Dolphin resolves it through its normal per-game configuration and NetPlay
// synchronizes the host's result. The remaining values enforce full GPU-to-RAM isolation, and
// Immediate XFB avoids per-frame SyncGPU stalls on live frames.
void ApplySessionEmulationSettings(NetPlay::NetSettings* settings);

// Sets the same values for this run of Dolphin. Netplay Replay playback boots without a NetPlay
// config layer and must run with the settings of the recorded session: dual core alone changes
// the emulated timing of the GPU FIFO, and with it what the game does.
void ApplySessionEmulationSettingsToCurrentRun(bool cpu_thread);
}  // namespace Rollback
