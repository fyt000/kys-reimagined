#pragma once

#include "UiTask.h"
#include <filesystem>

class UiSession;

namespace KysChess
{
UiTask<> runFighterEditor(UiSession& session, int fighterId, std::filesystem::path folder);
UiTask<> serveEditorClose(UiSession& session);
}
