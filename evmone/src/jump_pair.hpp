// Included within the interpreter's anonymous namespace, after invoke<Op>.
// Fuse only an immediately adjacent constant destination and branch. All
// exceptional cases retain the original two-instruction execution path.
template <Opcode Op>
[[release_inline]] inline Position jump_pair(const CostTable& costs,
    const uint256* bottom, Position pos, int64_t& gas, ExecutionState& state) noexcept
{
    if constexpr (Op == OP_PUSH1 || Op == OP_PUSH2) {
        constexpr unsigned width = Op - OP_PUSH1 + 1;
        const auto branch = pos.code_it[width + 1];
        if (branch == OP_JUMP || branch == OP_JUMPI) {
            const bool conditional = branch == OP_JUMPI;
            if (pos.stack_end < bottom + StackSpace::limit &&
                (!conditional || pos.stack_end > bottom)) {
                const int64_t cost = conditional ? 13 : 11;
                const bool taken = !conditional || bool(pos.stack_end[-1]);
                const uint64_t dest = width == 1 ? pos.code_it[1] :
                    (uint64_t{pos.code_it[1]} << 8) | pos.code_it[2];
                if (gas >= cost && (!taken || state.analysis.baseline->check_jumpdest(dest))) {
                    gas -= cost;
                    return {taken ? state.analysis.baseline->code().data() + dest :
                                    pos.code_it + width + 2,
                            pos.stack_end - unsigned(conditional)};
                }
            }
        }
    }
    return invoke<Op>(costs, bottom, pos, gas, state);
}
