#pragma once

#include <string>

namespace KysChess
{
class ChessGameSession;

namespace ProtocolDetail
{
struct RequestDto;

// Local JSONL only. Search never submits a decision to the source session.
std::string handleBattleSearch(const ChessGameSession& session, const RequestDto& request);
}
}
