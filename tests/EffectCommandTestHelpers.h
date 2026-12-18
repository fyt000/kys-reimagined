#ifndef KYS_TESTS_EFFECT_COMMAND_TEST_HELPERS_H
#define KYS_TESTS_EFFECT_COMMAND_TEST_HELPERS_H

#include "battle/BattleEffectCommandSystem.h"

namespace KysChess::Battle::Test
{

inline void applyEffects(BattleRuntimeState& state, std::span<const EffectCommand> commands)
{
    for (const auto& command : commands) CoreDetail::reduceEffectCommand(state, command);
}

inline EffectCommand commandFixture(EffectCommand command, EffectExecutionInputs execution)
{
    command.execution = std::move(execution);
    return command;
}

}  // namespace KysChess::Battle::Test

#endif // KYS_TESTS_EFFECT_COMMAND_TEST_HELPERS_H
