// Copyright 2022 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>

class ControllerInterface;

namespace ciface
{

namespace Core
{
class Device;
}

struct InputBackendStatus
{
  std::string name;
  // Whether the backend can find controllers at all, not whether it found any.
  bool started;
};

class InputBackend
{
public:
  InputBackend(ControllerInterface* controller_interface);

  virtual ~InputBackend();

  virtual void PopulateDevices() = 0;
  // Do NOT directly add/remove devices within here,
  // just add them to the removal list if necessary.
  virtual void UpdateInput(std::vector<std::weak_ptr<ciface::Core::Device>>& devices_to_remove);

  virtual void HandleWindowChange();

  // More than one when a backend covers several APIs, as the Windows one does.
  virtual std::vector<InputBackendStatus> GetStatus() const = 0;

  // Some backends add their devices from another thread. This waits until the devices that were
  // connected when PopulateDevices() ran have been added.
  virtual void WaitForDevices();

  ControllerInterface& GetControllerInterface();

private:
  ControllerInterface& m_controller_interface;
};

}  // namespace ciface
