// Included after invoke and jump_pair. A Boolean consumed immediately by a
// constant branch need not be materialized as a 256-bit EVM stack value.
template <Opcode Op>
[[release_inline]] inline Position condition_branch(const CostTable& costs,
    const uint256* bottom, Position pos, int64_t& gas, ExecutionState& state) noexcept
{
    if constexpr (Op == OP_LT || Op == OP_GT || Op == OP_SLT || Op == OP_SGT ||
                  Op == OP_EQ || Op == OP_ISZERO) {
        constexpr unsigned inputs = Op == OP_ISZERO ? 1 : 2;
        const auto* push = pos.code_it + 1;
        const bool invert = *push == OP_ISZERO;
        push += unsigned(invert);
        if ((*push == OP_PUSH1 || *push == OP_PUSH2) &&
            push[unsigned(*push - OP_PUSH1) + 2] == OP_JUMPI &&
            pos.stack_end >= bottom + inputs &&
            (inputs == 2 || pos.stack_end < bottom + StackSpace::limit)) {
            const unsigned width = *push - OP_PUSH1 + 1;
            const int64_t cost = 16 + 3 * unsigned(invert);
            if (gas >= cost) {
                const auto& a = pos.stack_end[-1];
                bool condition;
                if constexpr (Op == OP_ISZERO) condition = !bool(a);
                else {
                    const auto& b = pos.stack_end[-2];
                    if constexpr (Op == OP_LT) condition = a < b;
                    if constexpr (Op == OP_GT) condition = b < a;
                    if constexpr (Op == OP_SLT) condition = intx::slt(a, b);
                    if constexpr (Op == OP_SGT) condition = intx::slt(b, a);
                    if constexpr (Op == OP_EQ) condition = a == b;
                }
                condition ^= invert;
                const uint64_t target = width == 1 ? push[1] :
                    (uint64_t{push[1]} << 8) | push[2];
                if (!condition || state.analysis.baseline->check_jumpdest(target)) {
                    gas -= cost;
                    return {condition ? state.analysis.baseline->code().data() + target :
                                        push + width + 2, pos.stack_end - inputs};
                }
            }
        }
    }
    return jump_pair<Op>(costs, bottom, pos, gas, state);
}
