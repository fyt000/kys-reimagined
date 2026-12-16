#ifndef KYS_SRC_CHESS_REPLAY_HASH_H
#define KYS_SRC_CHESS_REPLAY_HASH_H

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace KysChess
{

using ChessSha256 = std::array<std::uint8_t, 32>;
using ChessEvidenceHash = std::array<std::uint8_t, 16>;

ChessSha256 chessSha256(std::span<const std::uint8_t> bytes);
ChessSha256 chessSha256(std::string_view bytes);
std::string chessSha256Hex(const ChessSha256& hash);
ChessSha256 chessSha256FromHex(std::string_view hex);
std::string chessEvidenceHashHex(const ChessEvidenceHash& hash);
ChessEvidenceHash chessEvidenceHashFromHex(std::string_view hex);
ChessEvidenceHash chessEvidenceHash(const ChessSha256& hash);

}

#endif // KYS_SRC_CHESS_REPLAY_HASH_H
