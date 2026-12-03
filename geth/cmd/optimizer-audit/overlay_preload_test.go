package main

import (
	"go-eth1.16.5-evm/ethdb/memorydb"
	"testing"
)

func TestDiscardPreloadWritesKeepsAnchorAndStrictReads(t *testing.T) {
	base := memorydb.New()
	defer base.Close()
	base.Put([]byte("account"), []byte("anchor"))
	base.Put([]byte("deleted"), []byte("original"))
	d := &overlayDB{Database: memorydb.New(), deleted: map[string]bool{}, reads: newBenchmarkReadCache(base)}
	defer func() { d.Database.Close() }()
	d.Get([]byte("account"))
	d.Get([]byte("deleted"))
	d.Put([]byte("account"), []byte("future"))
	d.Put([]byte("new-node"), []byte("future"))
	d.Delete([]byte("deleted"))
	if n := d.discardPreloadWrites(); n != 2 {
		t.Fatal(n)
	}
	d.reads.setStrict(true)
	for k, want := range map[string]string{"account": "anchor", "deleted": "original"} {
		got, err := d.Get([]byte(k))
		if err != nil || string(got) != want {
			t.Fatal(k, string(got), err)
		}
	}
	if _, err := d.Get([]byte("new-node")); err != errBenchmarkColdRead {
		t.Fatal(err)
	}
	d.Put([]byte("new-node"), []byte("replayed"))
	if got, err := d.Get([]byte("new-node")); err != nil || string(got) != "replayed" {
		t.Fatal(string(got), err)
	}
}
