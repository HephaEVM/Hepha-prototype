package vm

import "testing"

func TestBoundaryBatchCoalescesAndBoundsDelay(t *testing.T) {
	var w boundaryBatchWait
	if w.ready(0, 4) || !w.ready(1, 1) || !w.ready(4, 4) {
		t.Fatal("empty, legacy, or full batch handling")
	}
	for i := 0; i < 500; i++ {
		w.advance(2, false)
	}
	if w.ready(2, 4) {
		t.Fatal("repaying debt must not consume the collection deadline")
	}
	for i := 0; i < 2; i++ {
		w.advance(2, true)
		for attempt := 0; attempt < 100; attempt++ {
			if w.ready(2, 4) {
				t.Fatal("multiple attempts within one window bypassed collection")
			}
		}
	}
	w.advance(2, true)
	if !w.ready(2, 4) {
		t.Fatal("small batches must not starve")
	}
	w.advance(0, true)
	if w.ready(2, 4) {
		t.Fatal("empty queue must reset collection")
	}
}
