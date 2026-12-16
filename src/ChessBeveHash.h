#pragma once

#include "ChessReplayHash.h"

#include <glaze/beve.hpp>

#include <tuple>

namespace KysChess
{

template <typename... Values>
ChessSha256 chessBeveSha256(std::string_view domain, const Values&... values)
{
    constexpr std::uint16_t formatVersion = 1;
    const auto envelope = std::tuple{
        domain,
        formatVersion,
        std::tie(values...),
    };
    const auto encoded = glz::write_beve_untagged(envelope);
    return chessSha256(encoded.value());
}

template <typename... Values>
ChessEvidenceHash chessBeveEvidenceHash(std::string_view domain, const Values&... values)
{
    return chessEvidenceHash(chessBeveSha256(domain, values...));
}

}
