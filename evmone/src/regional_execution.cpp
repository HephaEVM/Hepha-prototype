// evmone: Fast Ethereum Virtual Machine implementation
// Copyright 2020 The evmone Authors.
// SPDX-License-Identifier: Apache-2.0

#include "baseline.hpp"
#include "baseline_instruction_table.hpp"
#include "execution_state.hpp"
#include "instructions.hpp"
#include "vm.hpp"
#include <memory>
#include "regions.hpp"
#include "cold_dispatch.hpp"

#ifdef NDEBUG
#define release_inline gnu::always_inline, msvc::forceinline
#else
#define release_inline
#endif

#ifdef __GNUC__
#define ASM_COMMENT(COMMENT) asm("# " #COMMENT)  // NOLINT(hicpp-no-assembler)
#else
#define ASM_COMMENT(COMMENT)
#endif

namespace evmone::regional
{
using namespace evmone::baseline;
namespace
{
/// Checks instruction requirements before execution.
///
/// This checks:
/// - if the instruction is defined
/// - if stack height requirements are fulfilled (stack overflow, stack underflow)
/// - charges the instruction base gas cost and checks is there is any gas left.
///
/// @tparam         Op            Instruction opcode.
/// @param          cost_table    Table of base gas costs.
/// @param [in,out] gas_left      Gas left.
/// @param          stack_top     Pointer to the stack top item.
/// @param          stack_bottom  Pointer to the stack bottom.
///                               The stack height is stack_top - stack_bottom.
/// @return  Status code with information which check has failed
///          or EVMC_SUCCESS if everything is fine.
template <Opcode Op>
inline evmc_status_code check_requirements(const CostTable& cost_table, int64_t& gas_left,
    const uint256* stack_top, const uint256* stack_bottom) noexcept
{
    static_assert(
        !instr::has_const_gas_cost(Op) || instr::gas_costs[EVMC_FRONTIER][Op] != instr::undefined,
        "undefined instructions must not be handled by check_requirements()");

    auto gas_cost = instr::gas_costs[EVMC_FRONTIER][Op];  // Init assuming const cost.
    if constexpr (!instr::has_const_gas_cost(Op))
    {
        gas_cost = cost_table[Op];  // If not, load the cost from the current revision cost table.

        // Negative cost marks an undefined instruction.
        // This check must be the first to produce the correct error code.
        // By definition not possible if defined since the first revision.
        if constexpr (instr::traits[Op].since != EVMC_FRONTIER)
        {
            if (INTX_UNLIKELY(gas_cost < 0))
                return EVMC_UNDEFINED_INSTRUCTION;
        }
    }

    // Check stack requirements first. This order is not required,
    // but it is nicer because a complete gas check may need to inspect operands.
    if constexpr (instr::traits[Op].stack_height_change > 0)
    {
        static_assert(instr::traits[Op].stack_height_change == 1,
            "unexpected instruction with multiple results");
        if (INTX_UNLIKELY(stack_top == stack_bottom + StackSpace::limit))
            return EVMC_STACK_OVERFLOW;
    }
    if constexpr (instr::traits[Op].stack_height_required > 0)
    {
        // Check stack underflow using pointer comparison <= (better optimization).
        static constexpr auto min_offset = instr::traits[Op].stack_height_required - 1;
        if (INTX_UNLIKELY(stack_top <= stack_bottom + min_offset))
            return EVMC_STACK_UNDERFLOW;
    }

    if constexpr (!instr::has_const_gas_cost(Op) || instr::gas_costs[EVMC_FRONTIER][Op] > 0)
    {
        if (INTX_UNLIKELY((gas_left -= gas_cost) < 0))
            return EVMC_OUT_OF_GAS;
    }

    return EVMC_SUCCESS;
}


/// The execution position.
struct Position
{
    code_iterator code_it;  ///< The position in the code.
    uint256* stack_end;     ///< The pointer to the stack end.
};

/// Helpers for invoking instruction implementations of different signatures.
/// @{
[[release_inline]] inline code_iterator invoke(void (*instr_fn)(StackTop) noexcept, Position pos,
    int64_t& /*gas*/, ExecutionState& /*state*/) noexcept
{
    instr_fn(pos.stack_end);
    return pos.code_it + 1;
}

[[release_inline]] inline code_iterator invoke(
    Result (*instr_fn)(StackTop, int64_t, ExecutionState&) noexcept, Position pos, int64_t& gas,
    ExecutionState& state) noexcept
{
    const auto o = instr_fn(pos.stack_end, gas, state);
    gas = o.gas_left;
    if (o.status != EVMC_SUCCESS)
    {
        state.status = o.status;
        return nullptr;
    }
    return pos.code_it + 1;
}

[[release_inline]] inline code_iterator invoke(void (*instr_fn)(StackTop, ExecutionState&) noexcept,
    Position pos, int64_t& /*gas*/, ExecutionState& state) noexcept
{
    instr_fn(pos.stack_end, state);
    return pos.code_it + 1;
}

[[release_inline]] inline code_iterator invoke(
    code_iterator (*instr_fn)(StackTop, ExecutionState&, code_iterator) noexcept, Position pos,
    int64_t& /*gas*/, ExecutionState& state) noexcept
{
    return instr_fn(pos.stack_end, state, pos.code_it);
}

[[release_inline]] inline code_iterator invoke(
    TermResult (*instr_fn)(StackTop, int64_t, ExecutionState&) noexcept, Position pos, int64_t& gas,
    ExecutionState& state) noexcept
{
    const auto result = instr_fn(pos.stack_end, gas, state);
    gas = result.gas_left;
    state.status = result.status;
    return nullptr;
}

/// A helper to invoke the instruction implementation of the given opcode Op.
template <Opcode Op>
[[release_inline]] inline Position invoke(const CostTable& cost_table, const uint256* stack_bottom,
    Position pos, int64_t& gas, ExecutionState& state) noexcept
{
    if (const auto status = check_requirements<Op>(cost_table, gas, pos.stack_end, stack_bottom);
        status != EVMC_SUCCESS)
    {
        state.status = status;
        return {nullptr, pos.stack_end};
    }
    const auto new_pos = invoke(instr::core::impl<Op>, pos, gas, state);
    const auto new_stack_top = pos.stack_end + instr::traits[Op].stack_height_change;
    return {new_pos, new_stack_top};
}


#include "jump_pair.hpp"
#include "condition_branch.hpp"

// Tracers must continue to observe each original instruction.
template <Opcode Op, bool TracingEnabled>
[[release_inline]] inline Position invoke_or_fused(const CostTable& costs,
    const uint256* bottom, Position pos, int64_t& gas, ExecutionState& state) noexcept
{
    if constexpr (TracingEnabled) return invoke<Op>(costs, bottom, pos, gas, state);
    else return condition_branch<Op>(costs, bottom, pos, gas, state);
}

// Cold plans survive transaction boundaries. Stop retrying an entry after four
// consecutive guard failures, as in the historical adaptive entry table. The
// replacement is the original opcode; guards never weaken and gas is unchanged.
inline void observe_cold_entry(const Plan& plan, size_t pc, bool committed) noexcept
{
    if (plan.dispatch_mode) {
        if(cold_dispatch::observe(plan,pc,committed))const_cast<uint8_t*>(plan.patched->code().data())[pc]=plan.original[pc];
        return;
    }
    if (!plan.adaptive || plan.observe || pc >= plan.rejected.size()) return;
    auto& failures = plan.rejected[pc];
    if (committed) { if (failures) failures = 0; }
    else if (++failures >= 4)
        const_cast<uint8_t*>(plan.patched->code().data())[pc] = plan.original[pc];
}

template <bool TracingEnabled>
int64_t dispatch(const CostTable& cost_table, ExecutionState& state, int64_t gas,
    const uint8_t* code, const Plan& plan, Tracer* tracer = nullptr) noexcept
{
    const auto stack_bottom = state.stack_space.bottom();

    // Code iterator and stack top pointer for interpreter loop.
    Position position{code, stack_bottom};
    uint8_t misses[256]{}, cooldown[256]{};

    while (true)  // Guaranteed to terminate because padded code ends with STOP.
    {
        if constexpr (TracingEnabled)
        {
            const auto offset = static_cast<uint32_t>(position.code_it - code);
            const auto stack_height = static_cast<int>(position.stack_end - stack_bottom);
            if (offset < state.original_code.size())  // Skip STOP from code padding.
            {
                tracer->notify_instruction_start(
                    offset, position.stack_end - 1, stack_height, gas, state);
            }
        }

        auto op = *position.code_it;
        EXECUTE_ORIGINAL:
        switch (op)
        {
#define ON_OPCODE(OPCODE)                                                                     \
    case OPCODE:                                                                              \
        ASM_COMMENT(OPCODE);                                                                  \
        if (const auto next = invoke_or_fused<OPCODE, TracingEnabled>(cost_table, stack_bottom, position, gas, state); \
            next.code_it == nullptr)                                                          \
        {                                                                                     \
            return gas;                                                                       \
        }                                                                                     \
        else                                                                                  \
        {                                                                                     \
            /* Update current position only when no error,                                    \
               this improves compiler optimization. */                                        \
            position = next;                                                                  \
        }                                                                                     \
        break;

            MAP_OPCODES
#undef ON_OPCODE

        case 0x0c: {

    const auto offset = static_cast<size_t>(position.code_it-code);
    const Region* region = offset<plan.entries.size()?plan.entries[offset]:nullptr;
    const auto slot=offset&255;
    if(cooldown[slot]) { --cooldown[slot]; op=plan.original[offset];goto EXECUTE_ORIGINAL; }
    if(!region){state.status=EVMC_UNDEFINED_INSTRUCTION;return gas;}
    // Native kernels retain their safety and commit checks. Avoid
    // another wrapper on success; retain ordered fallback and diagnostics.
    RegionResult result{nullptr,position.stack_end,gas};
    if(!plan.diagnostic && !plan.observe && region->kind==5) {
        result=region->native(plan,state,stack_bottom,position.stack_end,gas);
        if(state.status==EVMC_SUCCESS && !result.pc && region->next)
            result=run_region(*region->next,plan,state,stack_bottom,position.stack_end,gas);
    } else result=run_region(*region,plan,state,stack_bottom,position.stack_end,gas);
    if(state.status!=EVMC_SUCCESS)return result.gas;
    observe_cold_entry(plan,offset,result.pc!=nullptr);
    if(result.pc) { misses[slot]=0; }
    else { auto& n=misses[slot]; if(n<6)++n; cooldown[slot]=(1u<<n)-1; }
    if(result.pc){position={result.pc,result.end};gas=result.gas;if(result.original){op=plan.original[position.code_it-code];goto EXECUTE_ORIGINAL;}}
    else {
        if(plan.diagnostic)++plan.stats.fallback;
        op=plan.original[offset];goto EXECUTE_ORIGINAL;
    }
            break;
        }
        default:
            state.status = EVMC_UNDEFINED_INSTRUCTION;
            return gas;
        }
    }
    intx::unreachable();
}

#if EVMONE_CGOTO_SUPPORTED
template<bool DirectEntry>
int64_t dispatch_cgoto(
    const CostTable& cost_table, ExecutionState& state, int64_t gas, const uint8_t* code, const Plan& plan) noexcept
{
#pragma GCC diagnostic ignored "-Wpedantic"

    static constexpr void* cgoto_table[] = {
#define ON_OPCODE(OPCODE) &&TARGET_##OPCODE,
#undef ON_OPCODE_UNDEFINED
#define ON_OPCODE_UNDEFINED(OP) (OP == 0x0c ? &&TARGET_REGION : &&TARGET_OP_UNDEFINED),
        MAP_OPCODES
#undef ON_OPCODE
#undef ON_OPCODE_UNDEFINED
#define ON_OPCODE_UNDEFINED ON_OPCODE_UNDEFINED_DEFAULT
    };
    static_assert(std::size(cgoto_table) == 256);

    const auto stack_bottom = state.stack_space.bottom();

    // Code iterator and stack top pointer for interpreter loop.
    Position position{code, stack_bottom};
    uint8_t misses[256]{}, cooldown[256]{};

    goto* cgoto_table[*position.code_it];

#define ON_OPCODE(OPCODE)                                                                 \
    TARGET_##OPCODE : ASM_COMMENT(OPCODE);                                                \
    if (const auto next = condition_branch<OPCODE>(cost_table, stack_bottom, position, gas, state); \
        next.code_it == nullptr)                                                          \
    {                                                                                     \
        return gas;                                                                       \
    }                                                                                     \
    else                                                                                  \
    {                                                                                     \
        /* Update current position only when no error,                                    \
           this improves compiler optimization. */                                        \
        position = next;                                                                  \
    }                                                                                     \
    goto* cgoto_table[*position.code_it];

    MAP_OPCODES
#undef ON_OPCODE

TARGET_REGION: {
    const auto offset = static_cast<size_t>(position.code_it-code);
    const auto slot=offset&255;
    if(cooldown[slot]) { --cooldown[slot]; goto* cgoto_table[plan.original[offset]]; }
    RegionResult result{nullptr,position.stack_end,gas};
    if constexpr (DirectEntry) {
        Native first=cold_dispatch::lookup(plan,offset);
        if(first&&!plan.diagnostic&&!plan.observe) {
            result=first(plan,state,stack_bottom,position.stack_end,gas);
            if(state.status==EVMC_SUCCESS&&!result.pc) {
                const auto* region=plan.entries[offset];
                if(region&&region->next)result=run_region(*region->next,plan,state,stack_bottom,position.stack_end,gas);
            }
        } else {
            const auto* region=offset<plan.entries.size()?plan.entries[offset]:nullptr;
            if(!region){state.status=EVMC_UNDEFINED_INSTRUCTION;return gas;}
            result=run_region(*region,plan,state,stack_bottom,position.stack_end,gas);
        }
    } else {
        const Region* region=offset<plan.entries.size()?plan.entries[offset]:nullptr;
        if(!region){state.status=EVMC_UNDEFINED_INSTRUCTION;return gas;}
        if(!plan.diagnostic&&!plan.observe&&region->kind==5) {
            result=region->native(plan,state,stack_bottom,position.stack_end,gas);
            if(state.status==EVMC_SUCCESS&&!result.pc&&region->next)
                result=run_region(*region->next,plan,state,stack_bottom,position.stack_end,gas);
        } else result=run_region(*region,plan,state,stack_bottom,position.stack_end,gas);
    }
    if(state.status!=EVMC_SUCCESS)return result.gas;
    observe_cold_entry(plan,offset,result.pc!=nullptr);
    if(result.pc) { misses[slot]=0; }
    else { auto& n=misses[slot]; if(n<6)++n; cooldown[slot]=(1u<<n)-1; }
    if(result.pc){position={result.pc,result.end};gas=result.gas;if(result.original){goto* cgoto_table[plan.original[position.code_it-code]];}}
    else {
        if(plan.diagnostic)++plan.stats.fallback;
        goto* cgoto_table[plan.original[offset]];
    }
    goto* cgoto_table[*position.code_it];
}
TARGET_OP_UNDEFINED:
    state.status = EVMC_UNDEFINED_INSTRUCTION;
    return gas;
}
#endif
}  // namespace

evmc_result execute(VM& vm, const evmc_host_interface& host, evmc_host_context* ctx,
    evmc_revision rev, const evmc_message& msg, const CodeAnalysis& analysis, const Plan& plan) noexcept
{
    const auto code = analysis.code();
    const auto code_begin = code.data();
    auto gas = msg.gas;

    auto& state = vm.get_execution_state(static_cast<size_t>(msg.depth));
    state.reset(msg, rev, host, ctx, code);
    state.original_code = plan.original;

    state.analysis.baseline = &analysis;  // Assign code analysis for instruction implementations.

    const auto& cost_table = get_baseline_cost_table(state.rev);

    auto* tracer = vm.get_tracer();
    if (INTX_UNLIKELY(tracer != nullptr))
    {
        tracer->notify_execution_start(state.rev, *state.msg, code);
        gas = dispatch<true>(cost_table, state, gas, code_begin, plan, tracer);
    }
    else
    {
#if EVMONE_CGOTO_SUPPORTED
        if (vm.cgoto)
            gas = plan.dispatch_mode?dispatch_cgoto<true>(cost_table,state,gas,code_begin,plan):dispatch_cgoto<false>(cost_table,state,gas,code_begin,plan);
        else
#endif
            gas = dispatch<false>(cost_table, state, gas, code_begin, plan);
    }

    const auto result = make_execution_result(state, gas);

    if (INTX_UNLIKELY(tracer != nullptr))
        tracer->notify_execution_end(result);

    return result;
}

}
