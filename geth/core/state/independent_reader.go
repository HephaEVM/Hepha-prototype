package state

// CopyWithIndependentReader preserves the same state and pending changes as
// Copy, but does not retain the source reader's growing decoded-trie caches.
// This is useful for long-lived replay snapshots while the source continues
// processing unrelated transactions. Persistent database/code caches remain
// shared, and the copy reads the same original root beneath its copied changes.
func (s *StateDB) CopyWithIndependentReader() (*StateDB, error) {
	reader, err := s.db.Reader(s.originalRoot)
	if err != nil {
		return nil, err
	}
	copy := s.Copy()
	copy.reader = reader
	return copy, nil
}
