package vm

import (
	"bytes"
	"errors"
	"github.com/ethereum/go-ethereum/common"
	"github.com/holiman/uint256"
	"math/rand"
	"slices"
	"testing"
)

func TestStreamSpanPrefix(t *testing.T) {
	rng := rand.New(rand.NewSource(19811))
	var ops []OpCode
	for i, v := range stackSpanStart {
		if v {
			ops = append(ops, OpCode(i))
		}
	}
	for i := 0; i < 1400; i++ {
		var code []byte
		for j := 0; j < 30; j++ {
			op := ops[rng.Intn(len(ops))]
			code = append(code, byte(op))
			if op >= PUSH1 && op <= PUSH32 {
				p := make([]byte, int(op-PUSH1)+1)
				rng.Read(p)
				code = append(code, p...)
			}
			if rng.Intn(13) == 0 {
				code = append(code, byte(MLOAD))
			}
		}
		if i%4 == 0 {
			code = []byte{0x5b, 0x60, 0, 0x56}
		} // a real loop ending at its gas boundary
		if i%11 == 0 {
			code = []byte{0x60, 0, 0x60, 0xff, 0x57, 0x61, 2}
		}
		if i%17 == 0 {
			code = []byte{0x60, 4, 0x56, 0x60, 0x5b}
		}
		if i%3 == 0 {
			ops := []OpCode{LT, GT, EQ, ISZERO}
			code = []byte{byte(ops[(i/3)%len(ops)])}
			if i%2 == 0 {
				code = append(code, byte(ISZERO))
			}
			operand := len(code) + 1
			code = append(code, byte(PUSH1), 0, byte(JUMPI), byte(PUSH0), byte(STOP))
			dest := len(code)
			code = append(code, byte(JUMPDEST), byte(PUSH1), 7, byte(STOP))
			if i%5 == 0 {
				dest++
			}
			code[operand] = byte(dest)
		}
		n := rng.Intn(40)
		if i%31 == 0 {
			n = 1024
		}
		initial := make([]uint256.Int, n)
		for k := range initial {
			initial[k] = uint256.Int{rng.Uint64(), rng.Uint64(), rng.Uint64(), rng.Uint64()}
		}
		gas := uint64(rng.Intn(120))
		e := &EVM{table: &pragueInstructionSet}
		if i%15 == 0 {
			e.Cancel()
		}
		mk := func() (*Contract, *Stack) {
			c := NewContract(common.Address{}, common.Address{}, new(uint256.Int), gas, nil)
			c.Code = code
			return c, &Stack{data: slices.Clone(initial)}
		}
		c, s := mk()
		other, ref := mk()
		view := slices.Clone(code)
		if i%7 == 0 && len(view) > 4 {
			view[4] = byte(arithmeticEntryMarker)
		}
		end, _ := executeStackSpan(e, c, s, view, 0)
		pc := uint64(0)
		for pc < uint64(len(view)) {
			op := OpCode(view[pc])
			if !stackSpanStart[op] {
				break
			}
			// Truncated PUSH is deliberately deferred to the normal interpreter.
			if op >= PUSH1 && op <= PUSH32 && pc+2+uint64(op-PUSH1) > uint64(len(code)) {
				break
			}
			desc := pragueInstructionSet[op]
			n := len(ref.data)
			if n < desc.minStack || n > desc.maxStack || other.Gas < desc.constantGas {
				break
			}
			if op == JUMP || op == JUMPI {
				if e.abort.Load() {
					break
				}
				if (op == JUMP || !ref.data[n-2].IsZero()) && !other.validJumpdest(&ref.data[n-1]) {
					break
				}
			}
			other.Gas -= desc.constantGas
			ctx := &ScopeContext{Stack: ref, Contract: other}
			if _, err := desc.execute(&pc, e, ctx); err != nil {
				t.Fatal(err)
			}
			pc++
		}
		if pc != end || c.Gas != other.Gas || !slices.Equal(s.data, ref.data) {
			t.Fatalf("case %d: pc %d/%d gas %d/%d stack %d/%d", i, end, pc, c.Gas, other.Gas, len(s.data), len(ref.data))
		}
	}
}
func TestStreamSpanGasSchedule(t *testing.T) {
	for i, eligible := range stackSpanStart {
		if !eligible {
			continue
		}
		op := OpCode(i)
		expected := uint64(3)
		switch op {
		case PUSH0, POP:
			expected = 2
		case JUMPDEST:
			expected = 1
		case MUL:
			expected = 5
		case JUMP:
			expected = 8
		case JUMPI:
			expected = 10
		}
		d := stackSpanRules[op]
		if d.undefined || d.dynamicGas != nil || d.memorySize != nil || d.constantGas != expected {
			t.Fatalf("unverified burst price for %v", op)
		}
	}
}

func TestStreamRuntimeDifferential(t *testing.T) {
	cache := new(StreamRegions)
	cfg := Config{}.WithStreamRegions(cache)
	code := []byte{byte(PUSH1), 4, byte(JUMP), 0, byte(JUMPDEST), byte(PUSH1), 3, byte(PUSH1), 9, byte(SUB), byte(PUSH0), byte(MSTORE), byte(PUSH1), 32, byte(PUSH0), byte(RETURN)}
	hash := common.BytesToHash([]byte{1, 2, 3})
	for _, trusted := range []bool{false, true} {
		for _, gas := range []uint64{0, 3, 10, 11, 12, 15, 21, 24, 33, 34, 100} {
			run := func(config Config) ([]byte, error, uint64) {
				e := &EVM{table: &pragueInstructionSet, Config: config}
				c := NewContract(common.Address{}, common.Address{}, new(uint256.Int), gas, nil)
				if trusted {
					c.setResolvedCallCode(hash, code)
				} else {
					c.SetCallCode(hash, code)
				}
				out, err, _ := e.runSelected(c, nil, false)
				return out, err, c.Gas
			}
			v, ve, vg := run(Config{})
			w, we, wg := run(cfg)
			if !bytes.Equal(v, w) || !errors.Is(ve, we) || vg != wg {
				t.Fatalf("gas %d, trust %t: %x/%v/%d vs %x/%v/%d", gas, trusted, v, ve, vg, w, we, wg)
			}
		}
		_, present := cache.Load(hash)
		if present != trusted {
			t.Fatalf("cache trust %t, hit %t", trusted, present)
		}
	}
}
