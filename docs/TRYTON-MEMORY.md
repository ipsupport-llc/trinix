# Tryton's memory: the collector

docs/TRYTON.md ("Memory") has the summary; this is the design, why it
was chosen, and why it is sound on trivm. The code is os/lib/tygc.c.
It runs on riscv64 as well (since 2026-12-04; before, programs there
never collected): tld gives both machines `_data` and `_end`, and a
riscv64 pointer is an aligned 8-byte word, so the same conservative scan
of the data, the stack and the blocks finds every root.

## What it does

Every value of a Tryton program that lives in memory (str, bytes, list,
tuple, exception, socket, file, response, SSL context) is a block from
the collector. When enough has been allocated since the last
collection, the collector marks every block reachable from the roots
and frees the rest with free(). Nothing moves. A program runs in
memory bounded by what it keeps, not by what it has ever allocated.

- **Blocks.** `ty_gcalloc(n)` (zeroed; its words may be pointers, so a
  collection scans them), `ty_gcleaf(n)` (text and bytes: never
  scanned), `ty_gcfin(n, fin)` (scanned, and `fin(p)` runs when it is
  freed). Each comes from malloc with a header of two words (its size
  in trytes and its state: kind and mark) and has an entry in a table
  of all blocks. A collection sorts the table by address (the blocks
  since the last one are sorted and merged with the rest), so any word
  can be looked up by binary search.
- **Roots, conservative.** The C stack from the collector's frame up to
  `argv` (which crt0 passes from above `main`'s frame), after `setjmp`
  has put the callee-saved registers into a `jmp_buf` on it; and the
  program's data and bss, `_data` to `_end` (tld defines them). Every
  word-aligned word there that points anywhere into a block, from its
  header to one past its end, keeps the block. A list's item array and
  a socket's buffers are reached through the words of the blocks that
  hold them.
- **When.** Before an allocation, once the blocks allocated since the
  last collection add up to the live size after it (and at least 3^12
  trytes), so the heap stays within about twice what is live; when
  malloc fails (then once more before MemoryError); and at
  `gc.collect()`.
- **Finalizers.** A socket that is collected while open has its fd
  closed (CPython closes it too, without TLS's close_notify) and its TLS
  state freed; an SSL context frees its trust anchors. `close()` frees a
  socket's TLS state at once.
- **Not collected, not scanned.** What the runtime does not get from the
  collector: a tnn Model and everything libtnn allocates (weights, KV
  cache, logits), the TLS library's state, libc's (stdio buffers), the
  exception class table (names are literals), argv's strings, string
  literals. None of it is scanned, which keeps a collection's cost
  independent of the model, and none of it may hold the only pointer to
  a block.

A str's storage is a leaf on both machines. On riscv64 it contains
UTF-8 without a separate code point index. Text code may retain an
interior pointer while it walks that string, just as it does on trivm.

## Why this design

Three were weighed:

1. **Precise mark and sweep.** ty knows every variable's type, so it
   could register globals and keep a shadow stack of each function's
   pointer locals. But values that are live only inside an expression
   are not in any variable: `ty_exarg("ValueError", ty_scatn(2, "x",
   ty_str(n, "i")), "s")` holds the result of `ty_str` only in a pushed
   argument while `ty_scatn` allocates. And the runtime's C holds
   blocks in its own locals across allocations (`ty_ssplit` keeps the
   list while it makes each piece; `ty_sstrip` walks `s` forward before
   copying, so only an interior pointer is left). Every such place
   would have to register its locals, in the generated C and in all of
   the runtime, and one forgotten place frees a live value.
2. **Reference counting.** Deterministic, but every assignment, every
   temporary of the generated C and every runtime function would have
   to count, and a cycle would leak (v1's types cannot form one yet;
   classes would).
3. **Conservative roots** (chosen). The stack and the static data are
   scanned as words, so temporaries, the runtime's locals, the `TyTry`
   handlers and their `jmp_buf`s, `ty_cur`, `sys.argv` and any static of
   a library (the TLS glue's default context) are roots without anyone
   registering them. ty needs no change. The heap is scanned only where
   it can hold pointers: strings and bytes, by far most of the volume,
   are leaves. The price is that a word which happens to equal an
   address inside a block (an int in a list, a stale stack slot) keeps
   that block: memory is never freed too early, sometimes too late.

## Why it is sound on trivm

A conservative collector is correct when every pointer to a live block
is, at every moment it can collect, a word-aligned word on the stack,
in the data or bss, or in a scanned block. On trivm:

- **Pointers are plain words.** An address is a 27-trit word holding the
  tryte address (user space is 0..3^16, positive). Words are 3-aligned
  (malloc returns aligned blocks, trc pads structs to whole words and
  rounds every frame to whole words, tas and tld align data), so a scan
  in steps of one word from an aligned address sees every stored
  pointer. Nothing stores pointers split, xored or offset (there are no
  binary bit tricks in the runtime; a pointer to before a block would
  land in its header, which counts).
- **Registers.** trc's calling convention (docs/TOOLCHAIN.md): r1..r8
  and r15 are scratch and not live across a call, r9..r14 and r16..r23
  are callee-saved. A collection only starts inside an allocation, a
  call: whatever a caller keeps in a scratch register it has pushed
  first, and the callee-saved ones are either saved in some frame below
  or still in the registers, which `setjmp` (it saves exactly r9..r14
  and r16..r23, sp, fp and lr) copies into the collector's frame.
  trc computes into r1 and pushes nested operands and arguments as it
  goes, so a value pending while another argument allocates is on the
  stack.
- **Interior pointers.** Any address from a block's header to one past
  its end keeps it (`p++` loops end one past; a header of two words
  separates blocks, so one past the end of a block is never the start
  of the next).
- **Exceptions.** A `try` keeps its `TyTry` (with its `jmp_buf`) on the
  stack; after a `longjmp` the frames below sp are dead and are not
  scanned. The exception being raised is in `ty_cur` (bss).
- **One thread.** Tryton programs are single-threaded; the collector
  takes no locks and would not see other threads' stacks.

## Rules for the runtime

- Take every block of a Tryton value from `ty_gcalloc`/`ty_gcleaf`/
  `ty_gcfin`, a leaf only for data without pointers.
- Never keep the only pointer to a block in plain malloc memory (a C
  library's state, a malloc'd table): it is not scanned. A static
  variable is fine (bss is a root).
- A finalizer must not allocate or raise (it runs inside a sweep).
- `ty_lpop` clears the slot it vacates, so an item array holds nothing
  past its length.

## Checking it

- **`TY_GCSTRESS=1`** in the environment collects before every
  allocation and fills each freed block with -9841 trytes (a word of
  them is a negative address, which faults in user mode), so a block
  freed while still in use shows as wrong output or a crash at once.
  tests/ty/run.sh and tests/ty/net.sh run every program a second time
  this way (except the long gc*.ty).
- **`TY_GCSTATS=1`** prints, at exit, on stderr: collections, trytes
  allocated, blocks freed, the peak of the blocks in use, the live size
  after the last collection, and how far the heap (sbrk) grew.
- **tests/ty/gc.ty** allocates about 120M trytes (nearly three times a
  process's 43M) as strings, nested lists, list-of-list churn with a
  ring of kept rows, tuples, bytes and exceptions raised and caught,
  checks the results against CPython and that long-lived values are
  intact; run.sh requires its heap to stay under a sixth of a process.
- **tests/openai/run.sh** sends serve.ty 150 cheap requests (the model
  list, one-token completions, bad JSON, unknown URLs), notes the
  process's pages, sends 300 more and requires the pages to grow by at
  most 100.

## Numbers (2026-11-27)

- serve.ty: 14562 pages after loading, 14873 after 150 cheap requests,
  14882 after 450; in a longer run 14885 after 2150 requests and 14899
  after 2165 (the last 15 were the suite's, with longer prompts).
  Before the collector: about 10 pages per request, so a server
  stopped after some hundreds of requests. A request
  leaves about 7500 trytes of garbage; a collection every 70 or so.
- tests/ty/gc.ty: 119M trytes allocated in 218 collections, 289K
  blocks freed, at most 760K trytes in use, heap grown by 2.1M trytes.
- trilm.ty: 100.94M user instructions per token before and after
  (its loop allocates almost nothing, and a collection never scans the
  model); the same tokens.
- serve.ty under `TY_GCSTRESS=1` (a collection before every
  allocation) passes the whole openai suite: 95 requests, every answer
  equal to CPython's.
- The ty suite took 48 s with the stress pass and gc.ty (54 s before
  the collector without them, both next to a trilm run); the tynet
  suite 77 s with its stress pass. Scanning data and bss dominates a
  collection of a program that links the TLS library (the crypto
  port's tables are 120K words of bss): the range test is inlined in
  the scan loop, which made the tynet stress pass four times faster.

## Limits

- Conservative retention: an int that equals an address inside a block
  keeps it (lists of ints are scanned like lists of pointers).
- A collection costs a sort of the new blocks plus a scan of the stack,
  the data and bss, and the live scanned blocks; it stops the program
  meanwhile (no incremental collection).
- malloc's free blocks are not returned to the kernel, so a process
  keeps its largest heap.
- A file object of `makefile()` that is dropped unflushed is not
  flushed (CPython flushes when its count drops to zero).
