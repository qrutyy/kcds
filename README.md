# kcds

**kcds** (kernel concurrent data structures) is a collection of lock-free and
blocking data structures for the Linux kernel, together with the safe memory
reclamation (SMR) schemes they need and KUnit tests.

It started in [ls-bdd](https://github.com/qrutyy/ls-bdd), a log-structured
block device driver that uses the structures as its mapping index, and is now
a standalone library. Keys are `u64`, values are opaque pointers.

## Contents

| Directory   | What is inside                                                              |
|-------------|-----------------------------------------------------------------------------|
| `lockfree/` | lock-free B+-tree, RB-tree, skiplist, list and hash tables                  |
| `blocking/` | lock-based B+-tree, RB-tree, skiplist and hash table, same API as lock-free |
| `wq/`       | [kwq](https://github.com/qrutyy/kwq), a git submodule: the workqueues that run reclamation work in the background |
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
- No dependencies outside the kernel tree, one Kbuild fragment to use it.

## Usage

kcds is built with Kbuild. Add it to your module as a git submodule and include
`kcds.mk`:

```bash
git submodule add https://github.com/qrutyy/kcds src/kcds
git submodule update --init --recursive    # kcds brings kwq along
```

```make
# Kbuild of your module
KCDS_MODE := lf          # lf (lock-free, default) or sy (lock-based)
KCDS_HT   := debra       # dta (default), ebr, ebr+ or debra

KCDS_DIR := kcds         # where kcds is, relative to this Kbuild
include $(src)/$(KCDS_DIR)/kcds.mk

mymod-objs += $(kcds-objs)
```

The fragment extends `ccflags-y` with the include paths, so sources include
kcds headers by their path from the kcds root:

```c
#include "lockfree/skiplist.h"
#include "wq/wq.h"
```

The hash table picked by `KCDS_HT` is behind the header named by the
`KCDS_HT_IMPL_H` macro, so the code does not depend on the scheme:

```c
#include KCDS_HT_IMPL_H
```

KUnit suites are linked in when the kernel has KUnit; set `KCDS_TESTS := n` to
leave them out.

## Tests

`make` builds `kcds.ko` with the suites of the selected table against the
running kernel (or `KDIR=...`), `insmod kcds.ko` runs them:

```bash
make KCDS_HT=debra
```

## License

GPL-2.0-or-later, see [LICENSE](LICENSE).
