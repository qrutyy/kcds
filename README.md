# kcds

**kcds** (kernel concurrent data structures) is a collection of lock-free and
blocking data structures for the Linux kernel, together with the safe memory
reclamation (SMR) schemes they need and KUnit tests.

It was split out of [ls-bdd](https://github.com/qrutyy/ls-bdd), where the
structures serve as the block mapping index of a log-structured block device
driver.

## Contents

| Directory   | What is inside                                                              |
|-------------|-----------------------------------------------------------------------------|
| `lockfree/` | lock-free B+-tree, RB-tree, skiplist, list and hash tables                  |
| `blocking/` | lock-based B+-tree, RB-tree, skiplist and hash table, same API as lock-free |
| `wq/`       | shard and pool workqueues that run reclamation work in the background       |
| `common/`   | shared helpers (KUnit macros)                                               |

Each lock-free hash table lives in `lockfree/ht_<scheme>/` next to its
reclamation scheme and its own tests; the suites shared by all of them are in
`lockfree/ht_tests/`.

## Memory reclamation

| Scheme  | Directory            | Idea                                                          |
|---------|----------------------|---------------------------------------------------------------|
| `dta`   | `lockfree/ht_dta`    | DtA, recovers from stalled participants                       |
| `ebr`   | `lockfree/ht_ebr`    | epoch-based, limbo lists per participant                      |
| `ebr+`  | `lockfree/ht_ebr+`   | epoch-based, three limbo lists shared by the whole table      |
| `debra` | `lockfree/ht_debra`  | DEBRA, incremental scans and per-worker limbo lists           |

## Features

- Lock-free and blocking variants of the same structures, so they can be
  compared and swapped.
- Several SMR schemes behind one hash table interface.
- KUnit suites (regression, stress, performance) that run against every hash
  table implementation.
- No dependencies outside the kernel tree.

## Status

Extracted from ls-bdd, history preserved. The code still carries the `lsv_`
prefix of its origin; there is no standalone build yet.

## License

GPL-2.0-or-later, see [LICENSE](LICENSE).
