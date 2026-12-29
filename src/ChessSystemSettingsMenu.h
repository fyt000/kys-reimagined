#pragma once

#include "UiTask.h"

namespace KysChess
{
enum class SettingsMode { Chess, Swarm };
UiTask<> showSystemSettings(UiFlow ui, SettingsMode mode);
}
