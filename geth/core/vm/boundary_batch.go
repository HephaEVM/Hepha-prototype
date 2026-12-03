package vm

// Briefly coalesce admitted executors to amortize compiler startup. Only
// windows with positive preparation credit count toward the three-window
// deadline. The normal caller charges all analysis, compilation and loading;
// this gate neither grants credit nor prepares future code.
type boundaryBatchWait struct{ windows int }

func (w *boundaryBatchWait) advance(pending int, credit bool) {
	if pending == 0 {
		w.windows = 0
	} else if credit && w.windows < 3 {
		w.windows++
	}
}

func (w boundaryBatchWait) ready(pending, minimum int) bool {
	return pending > 0 && (minimum <= 1 || pending >= minimum || w.windows >= 3)
}
