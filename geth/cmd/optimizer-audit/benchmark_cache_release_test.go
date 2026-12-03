package main

import (
	"go-eth1.16.5-evm/ethdb/memorydb"
	"testing"
)

func TestReconstructionReleaseStillForbidsTimedIO(t *testing.T) {
	db := memorydb.New()
	defer db.Close()
	key := []byte("key")
	if err := db.Put(key, []byte("value")); err != nil {
		t.Fatal(err)
	}
	c := newBenchmarkReadCache(db)
	if _, err := c.Get(key); err != nil {
		t.Fatal(err)
	}
	c.releaseReconstructionCache()
	c.setStrict(true)
	if _, err := c.Get(key); err != errBenchmarkColdRead {
		t.Fatal("strict cache miss reached the source")
	}
	c.setStrict(false)
	if v, err := c.Get(key); err != nil || string(v) != "value" {
		t.Fatal("warmup could not reload original value")
	}
	c.setStrict(true)
	if v, err := c.Get(key); err != nil || string(v) != "value" {
		t.Fatal("prepared read failed")
	}
	reads, blocked := c.counts()
	if reads != 2 || blocked != 1 {
		t.Fatalf("read accounting changed: %d %d", reads, blocked)
	}
}
