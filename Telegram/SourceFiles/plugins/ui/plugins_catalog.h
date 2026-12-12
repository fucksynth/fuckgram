/*
This file is part of fuckgram, a Telegram Desktop client based on AyuGram.

For license and copyright information please follow this link:
https://github.com/fucksynth/fuckgram/blob/main/LICENSE
*/
#pragma once

#include "settings/settings_type.h"

namespace Settings {

// Settings > Plugins > Plugin catalog: verified and own channels.
[[nodiscard]] Type PluginsCatalogId();

// Once a day looks at the signed list of the official catalog and says
// when installed plugins have newer versions there.
void StartPluginUpdateChecks(rpl::lifetime &lifetime);

} // namespace Settings
