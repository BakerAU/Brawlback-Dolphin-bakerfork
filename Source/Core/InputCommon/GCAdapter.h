// Copyright 2014 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <functional>

#include "Common/CommonTypes.h"

struct GCPadStatus;

namespace GCAdapter
{
void Init();
void ResetRumble();
void Shutdown();
void SetAdapterCallback(std::function<void(void)> func);

// Buttons have PAD_GET_ORIGIN set on new connection
// Netplay and CSIDevice_GCAdapter make use of this.
GCPadStatus Input(int chan);

void Output(int chan, u8 rumble_command);
bool IsDetected(const char** error_message);
bool DeviceConnected(int chan);

// Which adapter port to read for a player who only has one controller. We stay on the port we're
// already reading while it has a controller in it, so plugging in a second controller mid-match
// doesn't take over. If ours is empty we move to the first port that isn't, and if they're all
// empty we stay put.
constexpr int ChoosePort(const std::array<bool, 4>& connected, int current_port)
{
  if (connected[current_port])
    return current_port;
  for (std::size_t port = 0; port < connected.size(); ++port)
  {
    if (connected[port])
      return static_cast<int>(port);
  }
  return current_port;
}

// ChoosePort with what's plugged into the adapter right now.
int FindConnectedPort(int current_port);

void ResetDeviceType(int chan);

// Callable from any thread. Returns 0 when the adapter is not detected.
double GetCurrentPollRate();


bool IsReadingAtReducedRate(); 

}  // namespace GCAdapter
