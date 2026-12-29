// Copyright 2020 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace ciface::WGInput
{
void Init();
void DeInit();
void PopulateDevices();
bool IsInit();
void WaitForDevices();

}  // namespace ciface::WGInput
