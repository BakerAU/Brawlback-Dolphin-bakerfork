// Copyright 2016 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

namespace Config
{
class ConfigLayerLoader;
}

namespace NetPlay
{
struct NetSettings;
}

namespace ConfigLoaders
{
std::unique_ptr<Config::ConfigLayerLoader>
GenerateNetPlayConfigLoader(const NetPlay::NetSettings& settings);

// Adds the layer above for a match that's about to boot. Every PC has to agree on what's in each
// controller port and Wii Remote slot, so this drops anything set for only this run, which would
// otherwise win over the match.
void AddNetPlayLayer(const NetPlay::NetSettings& settings);
}
