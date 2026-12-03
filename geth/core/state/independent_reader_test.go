package state

import (
	"github.com/ethereum/go-ethereum/common"
	"github.com/holiman/uint256"
	"go-eth1.16.5-evm/core/types"
	"testing"
)

func TestIndependentReaderPreservesPendingState(t *testing.T) {
	db := NewDatabaseForTesting()
	s, err := New(types.EmptyRootHash, db)
	if err != nil {
		t.Fatal(err)
	}
	a, b := common.HexToAddress("0x111"), common.HexToAddress("0x222")
	k, v := common.HexToHash("0x01"), common.HexToHash("0x02")
	s.SetBalance(a, uint256.NewInt(1000), 0)
	s.SetBalance(b, uint256.NewInt(2000), 0)
	s.SetState(a, k, v)
	s.SetState(b, k, v)
	root, _, err := s.CommitWithUpdate(1, true, true)
	if err != nil {
		t.Fatal(err)
	}
	if err = db.TrieDB().Commit(root, false); err != nil {
		t.Fatal(err)
	}
	s, err = New(root, db)
	if err != nil {
		t.Fatal(err)
	}
	s.SetNonce(a, 7, 0)
	s.SetState(a, k, common.HexToHash("0x03"))
	s.Finalise(true)
	s.AddBalance(a, uint256.NewInt(17), 0)
	s.SetTransientState(a, k, v)
	s.AddSlotToAccessList(a, k)
	s.AddRefund(12)
	x := s.Copy()
	y, err := s.CopyWithIndependentReader()
	if err != nil {
		t.Fatal(err)
	}
	if y.reader == s.reader {
		t.Fatal("reader cache is still shared")
	}
	// Mutating the source after capture must not affect either snapshot.
	s.SetState(a, k, common.HexToHash("0x99"))
	for _, c := range []*StateDB{x, y} {
		if c.GetBalance(a).Uint64() != 1017 || c.GetNonce(a) != 7 || c.GetState(a, k) != common.HexToHash("0x03") {
			t.Fatal("pending state changed")
		}
		if c.GetBalance(b).Uint64() != 2000 || c.GetState(b, k) != v {
			t.Fatal("fresh reader returned different persisted state")
		}
		if c.GetTransientState(a, k) != v || c.GetRefund() != 12 {
			t.Fatal("transaction context changed")
		}
		if _, ok := c.SlotInAccessList(a, k); !ok {
			t.Fatal("access list lost")
		}
		snap := c.Snapshot()
		c.SetState(a, k, common.HexToHash("0x42"))
		c.SetBalance(b, uint256.NewInt(1), 0)
		c.RevertToSnapshot(snap)
	}
	if x.IntermediateRoot(true) != y.IntermediateRoot(true) {
		t.Fatal("state roots differ")
	}
}
