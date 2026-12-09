# trivm ISA v2 — a ternary RISC

This file is the hardware contract. The emulator (`emulator/`), the
assembler (`tools/tas/tas.c`), the disassembler and the kernel all follow it.

## Data

| unit  | trits | range                 | notes                          |
|-------|-------|-----------------------|--------------------------------|
| trit  | 1     | −1, 0, +1             | balanced ternary digit         |
| tryte | 9     | ±9 841                | addressable unit, a "char"     |
| word  | 27    | ±3 812 798 742 493    | registers, instructions        |

Addresses count trytes. A word is three trytes at an address divisible
by 3; a misaligned word access faults. Arithmetic wraps modulo 3²⁷ into
the balanced range. Storing a word into a tryte keeps the low 9 trits.

## Registers

`r0..r26`, one word each. `r0` reads as 0 and ignores writes.
Software conventions: `r24 = sp`, `r25 = fp`, `r26 = lr`.

One flag, `nz`: a single trit holding the sign of the last ALU result
(−1 less, 0 equal, +1 greater). There is no carry flag.

## Encoding

Fields are trit slices; trit 0 is the least significant.

```
 R  │ op 22..26 │ rd 17..21 │ rs1 12..16 │ rs2 7..11 │ 0..6 unused │
 I  │ op 22..26 │ rd 17..21 │ rs1 12..16 │ imm 0..11 (±265 720)     │
 U  │ op 22..26 │ rd 17..21 │ imm 0..16 (±64 570 080)              │
 B  │ op 22..26 │ cond 17..21 │ off 0..16 (words, from next pc)     │
 X  │ op 22..26 │ rd 17..21 │ rs1 12..16 │ rs2 7..11 │ disp 0..6 (±1093) │
```

X is R with a displacement in the low trits: the indexed loads and
stores take an array element `base[i]` (and a field at a fixed offset
from it) in one instruction; tas writes them `LDWX rd, base, index[, disp]`.

The all-zero word decodes as opcode 0, which is illegal: running into
zeroed memory faults instead of sliding.

## Instructions

`nz` column: `*` sets nz = sign(result); `-` leaves it alone.

| op | name  | fmt | effect                                         | nz |
|----|-------|-----|------------------------------------------------|----|
| 0  | —     |     | illegal instruction fault                      |    |
| 1  | HALT  | R   | stop the machine, exit code = r1 (S only)      | -  |
| 2  | TRAP  | U   | system call exception, EVAL = imm              | -  |
| 3  | RFE   | R   | return from exception (S only)                 | -  |
| 4  | WFI   | R   | sleep until an IRQ is pending (S only)         | -  |
| 5  | NOP   | R   |                                                | -  |
| 10 | ADD   | R   | rd = rs1 + rs2                                 | *  |
| 11 | SUB   | R   | rd = rs1 − rs2                                 | *  |
| 12 | MUL   | R   | rd = rs1 × rs2                                 | *  |
| 13 | DIV   | R   | rd = rs1 / rs2, truncated toward 0             | *  |
| 14 | MOD   | R   | rd = rs1 − (rs1/rs2)·rs2                       | *  |
| 15 | SHL   | R   | rd = rs1 shifted by rs2 trits (rs2<0: right)   | *  |
| 16 | CMP   | R   | nz = sign(rs1 − rs2)                           | *  |
| 17 | TMIN  | R   | tritwise min (ternary AND)                     | *  |
| 18 | TMAX  | R   | tritwise max (ternary OR)                      | *  |
| 19 | TMUL  | R   | tritwise product (ternary XNOR)                | *  |
| 20 | TSUM  | R   | rd = the sum of the 27 trits of rs1 (−27..27)  | *  |
| 21 | TDOT  | R   | rd = Σ trit_i(rs1) · trit_i(rs2): a ternary dot product of 27 pairs | * |
| 30 | ADDI  | I   | rd = rs1 + imm                                 | *  |
| 31 | MULI  | I   | rd = rs1 × imm                                 | *  |
| 32 | DIVI  | I   | rd = rs1 / imm, truncated toward 0             | *  |
| 33 | MODI  | I   | rd = rs1 mod imm (C remainder)                 | *  |
| 34 | SHLI  | I   | rd = rs1 shifted by imm trits                  | *  |
| 35 | CMPI  | I   | nz = sign(rs1 − imm)                           | *  |
| 36 | TEXT  | I   | rd = field of rs1, pos = imm mod 27, len = imm div 27 | * |
| 37 | TINS  | I   | field of rd (same imm) = low trits of rs1      | *  |
| 40 | LUI   | U   | rd = imm × 3¹²                                 | -  |
| 41 | MOVI  | U   | rd = imm                                       | -  |
| 50 | LDT   | I   | rd = tryte [rs1 + imm]                         | -  |
| 51 | STT   | I   | tryte [rs1 + imm] = rd                         | -  |
| 52 | LDW   | I   | rd = word [rs1 + imm]                          | -  |
| 53 | STW   | I   | word [rs1 + imm] = rd                          | -  |
| 54 | CAS   | R   | atomic: old = word [rs1]; if old = rd then word [rs1] = rs2; rd = old | nz = sign(old − rd) |
| 55 | LDTX  | X   | rd = tryte [rs1 + rs2 + disp]                  | -  |
| 56 | STTX  | X   | tryte [rs1 + rs2 + disp] = rd                  | -  |
| 57 | LDWX  | X   | rd = word [rs1 + rs2·3 + disp]                 | -  |
| 58 | STWX  | X   | word [rs1 + rs2·3 + disp] = rd                 | -  |
| 60 | B     | B   | conditional branch, see below                  | -  |
| 61 | JALR  | I   | rd = next pc; pc = rs1 + imm·3                 | -  |

Shifts are trit shifts: left multiplies by 3ⁿ, right drops low trits,
which in balanced ternary rounds to nearest rather than truncating.

A full 27-trit constant takes `LUI rd, hi` + `ADDI rd, rd, lo` with
lo in ±265 720. Balanced digits make the split exact: no sign-extension
correction as on binary RISC. Any RAM address fits `MOVI` directly.

### Branch condition

`cond` trits 0, 1, 2 say whether to branch when nz is −1, 0, +1.
Trit 3 is link: `lr = next pc` when the branch is taken.

```
 lt {−}  eq {0}  gt {+}  le {−,0}  ge {0,+}  ne {−,+}  jmp {−,0,+}
 call = jmp + link
```

## Floating point

trivm has a ternary floating-point unit. Values live in the ordinary
registers: a `float` in one register, a `double` in a register pair
`rN:rN+1` (rN holds the low 27 trits; rN is r1..r25). In memory a
double is two words, low word first.

```
 float   27 trits = mantissa M (trits 0..20)  + exponent E (21..26)
 double  54 trits = mantissa M (trits 0..44)  + exponent E (45..53)
 value   M × 3^(E − 20)   (float)     M × 3^(E − 44)   (double)
```

**Mantissa.** M is balanced ternary, so there is no sign bit: negating
a number negates M. A normalized M has its top trit nonzero, which puts
|M| / 3^(P−1) in [½, 1½), where P is 21 or 45.

**Zero** is M = 0, E = 0, so the all-zero word is 0.0. There is no
negative zero.

**Special values** use the largest exponent (364 for float, 9841 for
double). There M = 0 is NaN, M > 0 is +∞ and M < 0 is −∞.

**Inputs.** Every word is a valid operand. M = 0 with any other exponent
is zero, and an unnormalized M is read for its exact value. Results are
always canonical.

**Overflow and underflow.** An overflow gives ±∞. A result below the
smallest normal magnitude flushes to zero.

| type   | mantissa trits | decimal digits | largest      | smallest normal |
|--------|----------------|----------------|--------------|-----------------|
| float  | 21             | 10.0           | 2.3 · 10^173 | 1.1 · 10^−174   |
| double | 45             | 21.5           | 1.1 · 10^4695| 2.2 · 10^−4696  |

**Rounding.** Every operation computes its exact result and rounds once
to the nearest representable value. Balanced ternary rounds to nearest
by dropping low trits, so sums, products and conversions from integers
can never tie. A quotient can: 1/2 is 0.111…, exactly halfway between
two neighbours. Ties go to the even mantissa.

Operations (R-type: rd, rs1, rs2; unused fields should be r0 and are ignored):

| op | name   | effect                                                   |
|----|--------|----------------------------------------------------------|
| 70 | FADD   | rd = rs1 + rs2                                           |
| 71 | FSUB   | rd = rs1 − rs2                                           |
| 72 | FMUL   | rd = rs1 × rs2                                           |
| 73 | FDIV   | rd = rs1 / rs2 (x/0 = ±∞ for x ≠ 0, 0/0 = NaN)           |
| 74 | FCMP   | nz = sign(rs1 − rs2); unordered (a NaN operand): nz = +1 |
| 75 | FCVTIF | rd = (float) rs1, rs1 an integer                         |
| 76 | FCVTFI | rd = (integer) rs1, truncated toward 0                   |
| 77 | FNEG   | rd = −rs1                                                |
| 78 | FSQRT  | rd = √rs1 (negative: NaN)                                |
| 80 | DADD   | rd:rd+1 = rs1:rs1+1 + rs2:rs2+1                          |
| 81 | DSUB   |                                                          |
| 82 | DMUL   |                                                          |
| 83 | DDIV   |                                                          |
| 84 | DCMP   | nz = sign(rs1 − rs2), as FCMP                            |
| 85 | DCVTID | rd:rd+1 = (double) rs1, rs1 an integer                   |
| 86 | DCVTDI | rd = (integer) rs1:rs1+1, truncated toward 0             |
| 87 | DCVTFD | rd:rd+1 = (double) rs1, rs1 a float                      |
| 88 | DCVTDF | rd = (float) rs1:rs1+1                                   |
| 89 | DNEG   | rd:rd+1 = −rs1:rs1+1                                     |
| 90 | DSQRT  | rd:rd+1 = √rs1:rs1+1                                     |

**Notes on individual operations.**
- **Pairs.** A pair operand must not start at r0 or r26. Both source
  pairs are read before rd:rd+1 is written, so operands may overlap.
- **Comparisons.** An unordered compare sets nz = +1. A compiler tests
  only lt, le, eq and ne, swapping the operands for > and >=, so every
  ordered test on a NaN is false and != is true.
- **Float to integer.** FCVTFI and DCVTDI saturate at ±(3^27 − 1)/2;
  NaN converts to 0.

## Privilege and exceptions

Two modes: supervisor (S) and user (U). Reset starts in S with IRQs off,
the timer off and pc at the boot image entry.

An exception (TRAP, fault, or IRQ) does, atomically:

```
 ESTAT  = { trit0: nz, trit1: mode (+1 = U, 0 = S), trit2: ie (+1 on) }
 EPC    = faulting pc (faults) / next pc (TRAP, IRQ)
 ECAUSE = cause,  EVAL = detail
 mode = S,  ie = 0,  pc = TVEC
```

`RFE` restores nz, mode and ie from ESTAT and jumps to EPC. No general
register changes on entry or exit, so a handler can save the full
context. It starts with only `SCRATCH0/1` to stash registers in.

| cause | name    | EVAL              | raised by                         |
|-------|---------|-------------------|-----------------------------------|
| 1     | SYSCALL | TRAP imm          | TRAP                              |
| 2     | IRQ     | irq number        | pending IRQ while ie = 1          |
| 3     | PFLT_R  | virtual address   | fetch/load of an unmapped page    |
| 4     | PFLT_W  | virtual address   | store to unmapped/read-only page  |
| 5     | ILLEGAL | instruction word  | unknown opcode                    |
| 6     | DIV0    | 0                 | DIV/MOD/DIVI/MODI by zero         |
| 7     | PRIV    | address or opcode | U mode: negative address, HALT/RFE/WFI |
| 8     | ALIGN   | address           | misaligned word access or jump    |

A fault in S mode is a kernel bug: the emulator prints a crash report
and stops with exit code 70. The report has the cause, the registers and
a backtrace along the fp chain, symbolized when `-s kernel.map` is
given. `HALT` with r1 = 99 (the kernel's panic) prints the same report.

## Memory management

In S mode addresses are physical. In U mode every fetch, load and store
goes through a single-level page table:

```
 page size  = 2 187 trytes (3⁷ = 729 words), equal to a disk sector
 page       = va / 2187, offset = va mod 2187
 va < 0 or page >= PTLEN   -> fault
 pte = word [PTBR + 3·page]
   0   unmapped          -> PFLT_R / PFLT_W
   +f  frame f, read/write
   −f  frame f, read-only (stores fault with PFLT_W)
 pa  = f·2187 + offset
```

The sign of a PTE is its write permission.

## Device and control registers

Negative addresses are not memory. They select device and control
registers, one word each. In U mode any negative address raises PRIV.

| addr | name     | access | meaning                                     |
|------|----------|--------|---------------------------------------------|
| −1   | CON_OUT  | w      | write one character (codepoint)             |
| −2   | CON_STAT | r      | +1 input ready, 0 none, −1 end of input     |
| −3   | CON_IN   | r      | next codepoint, 0 none, −1 end of input     |
| −4   | CON_ROWS | r      | terminal rows available to the guest        |
| −5   | CON_COLS | r      | terminal columns                            |
| −6   | CON_TTY  | r      | +1 when the console is an interactive terminal, 0 when its input is a pipe or a file |
| −7   | CON_MODE | w      | 1 (at power-on): a newline (10) reaches a terminal as CR LF; 0: as a bare line feed, which moves down without going to the line's start. Output to a pipe or a file is the newline alone either way |
| −10  | BLK_CMD  | w      | +1 read sector to RAM, −1 write RAM to sector, 0 flush |
| −11  | BLK_SECT | rw     | sector number                               |
| −12  | BLK_BUF  | rw     | physical address (word aligned)             |
| −13  | BLK_STAT | r      | 0 ok, −1 error                              |
| −14  | BLK_SIZE | r      | sectors on the disk (0 = no disk)           |
| −20  | IE       | rw     | +1 IRQs enabled                             |
| −21  | IPEND    | r      | lowest pending IRQ number, 0 none           |
| −22  | IACK     | w      | clear pending IRQ n; the console's (2) stays when the guest read CON_STAT or CON_IN since its last IACK and input or its end came after that read |
| −30  | MEMSZ    | r      | RAM size in trytes                          |
| −40  | TVEC     | rw     | exception handler address                   |
| −41  | EPC      | rw     |                                             |
| −42  | ECAUSE   | r      |                                             |
| −43  | EVAL     | r      |                                             |
| −44  | ESTAT    | rw     |                                             |
| −45  | SCRATCH0 | rw     | free for the handler                        |
| −46  | SCRATCH1 | rw     |                                             |
| −50  | PTBR     | rw     | physical address of the page table          |
| −51  | PTLEN    | rw     | entries in the page table                   |
| −52  | HARTID   | r      | this hart's number, 0 .. NHARTS−1           |
| −53  | NHARTS   | r      | harts in the machine                        |
| −54  | IPI      | w      | raise IRQ 3 on hart n                       |
| −55  | HART_PC  | rw     | start address for the next HART_START       |
| −56  | HART_START | w    | start hart n at HART_PC (S mode, ie = 0)    |
| −60  | TMR      | rw     | timer period in ms, 0 = off                 |
| −61  | CLOCK    | r      | ms since power-on                           |
| −62  | RTC      | r      | wall clock: seconds since 1970-01-01 UTC    |
| −63  | INSTRET  | r      | instructions retired, in thousands          |
| −64  | UINSTRET | r      | of those, in U mode, in thousands           |
| −65  | IDLEMS   | r      | ms spent waiting in WFI                     |
| −67  | BOOTARGS | rw     | write an index; each read returns the next character of the boot arguments (trivm -B) |
| −66  | HOSTINFO | rw     | write an index; each read returns the next character of a description of the host CPU (0 at the end) |
| −68  | ENTROPY  | r      | 32 random bits (0 .. 2³²−1) from the host's cryptographic random source (getentropy); each read gives new ones |
| −80  | NET_MACLO| r      | the NIC's MAC address, low 32 bits          |
| −81  | NET_MACHI| r      | the MAC address, high 16 bits               |
| −82  | NET_TXADDR | rw   | physical address of a frame to send         |
| −83  | NET_TXLEN| w      | length in bytes: writing it sends the frame |
| −84  | NET_RXADDR | rw   | physical address of the receive buffer      |
| −85  | NET_RXLEN| r      | bytes of the frame received there, 0 = none |
| −86  | NET_RXCTL| w      | 1 arms the receive buffer for one frame, 0 disarms it |
| −87  | NET_STAT | r      | +1 link up, 0 no NIC                        |
| −112 .. −119, −144 .. −151, −176 .. −183 | | | cards 1, 2 and 3: the same eight registers, 32·k below card 0's |
| −70  | MON_FREE | rw     | hint for the status line: free page frames  |
| −71  | MON_NPROC| rw     | hint for the status line: process count     |

IRQ numbers: 1 timer, 2 console input, 3 IPI, 4 network receive,
5 host power button. Hart 0 sees IRQ 5 when the host requests an
orderly power-off. It stays pending until IACK. The console IRQ is
raised when new input arrives (edge style); the handler need not drain
it all.

## Several harts

A machine has NHARTS harts (trivm -c N; 1 by default). They share
memory and devices.

- Each hart has its own registers, pc, mode, ie, the trap registers
  (TVEC, EPC, ECAUSE, EVAL, ESTAT, SCRATCH0/1), PTBR/PTLEN with its
  TLB, its timer (TMR) and its pending IRQs.
- Hart 0 starts at reset. The others wait until a HART_START names
  them, and then begin at HART_PC in S mode with IRQs off.
- Device IRQs (console, network and power) go to hart 0. IPI raises IRQ 3 on the hart it
  names. A pending IPI stays pending until IACK, so WFI after it returns
  at once.
- Memory is sequentially consistent for each hart's own accesses.
  Between harts, CAS is the synchronization point: a CAS orders all
  earlier loads and stores of its hart before it and all later ones
  after it. A lock is therefore taken and released with CAS; a plain
  STW does not publish a hart's earlier stores.
- HALT on any hart stops the machine.

## Network interface

Up to four Ethernet cards, 0 to 3. Card k's registers are card 0's
(NET_MACLO .. NET_STAT, −80 .. −87) minus 32·k, and every card works
as described here. Which cards exist comes from the command line
(docs/NET.md "Several cards"): `-n`, `-N` or `--tap` make card 0 the
gateway's (docs/NET.md has the gateway behind it) and each `--link DIR`
adds the next card, on a hub shared with other emulators. A card that
is not there reads 0 in every register, NET_STAT too; the cards that
exist are numbered from 0 without gaps. All cards raise IRQ 4: on it,
a driver looks at every card's RXLEN.

Frames are bytes, one byte (0..255) per tryte, without preamble or
CRC: 14-byte header, payload, at most 1514 bytes in all. Frames to the
guest are padded with zeros to at least 60 bytes, so the length of a
packet comes from its own header (the IP total length), not RXLEN. The
NIC takes shorter frames from the guest too (an ARP request is 42 bytes).

- **Sending.** Store the frame at TXADDR (any tryte address) and write
  its length to TXLEN. The frame is gone by the time the store retires.
  A frame is dropped if its length is outside 14..1514, it does not
  lie inside RAM, or a tryte of it is outside 0..255.
- **Receiving.**
  - Point RXADDR at a buffer of at least 1514 trytes, then write 1 to
    RXCTL. Arming sets RXLEN to 0.
  - The next frame is copied there, RXLEN says its length, IRQ 4 is
    raised (to hart 0), and the buffer is disarmed.
  - Read RXLEN, take the frame, IACK 4 and arm again.
  - Writing 0 to RXCTL disarms the buffer without a frame: a driver
    does this before its buffer goes away (on rmmod, for example).
    Other values are ignored.
  - Frames that arrive while the buffer is disarmed wait in the NIC, up
    to 256 of them; beyond that they are dropped. A frame that would
    not fit inside RAM at RXADDR is dropped, and the buffer stays armed.
  - Hart 0 copies the frame in between instructions, within about a
    thousand instructions of the frame arriving or of the arming; a
    hart in WFI is woken for it.
- The gateway's or TAP card's MAC is 52:54:00:12:34:56 (MACHI 0x5254,
  MACLO 0x00123456). A link card's is 52:55 followed by the emulator's
  process ID in three bytes and the card's number: unique among the
  emulators of one host, the same across a guest reboot.
- Without -n, -N, --tap or --link there is no NIC: every NET register
  reads 0 (NET_STAT too) and writes are ignored.

The disk transfers one sector (729 words) per command and is done by the
time the command store retires. Sector contents are words. The host
backing file holds 729 little-endian u64 BCT words per sector.

Each write reaches the backing file when the command retires; the host
may still hold it in its own cache. Command 0, **flush**, puts every
write so far on the host's disk (fsync(2) of the file, F_FULLFSYNC on
macOS, so the drive's own cache too; FlushFileBuffers on Windows)
before it retires; BLK_SECT and BLK_BUF are not used, and BLK_STAT is
0, −1 when there is no disk, or −2 when the host's flush failed. An
emulator older than the command refuses it with −1, so a guest can
tell. A flush with no write since the last one that worked asks
nothing of the host and is 0 at once. The emulator also flushes the
file when the guest powers off or reboots, and when it exits with a
disk attached (Ctrl-], a fatal error); one of those that fails is
reported on stderr. With `$TRIVM_FLUSH_LOG` naming a file (opened
once, with the disk), each flush that worked appends a line to it:
`guest` (command 0), `halt` (power-off or reboot) or `exit`, followed
by ` clean` when there was nothing to write; the isa and posix suites
read it.

## Boot

The emulator loads a TRI1 raw image (normally the BIOS) at its base
address and starts at its entry in S mode. The BIOS (linked at 3^14)
reads sector 0 of the disk (the boot block, docs/OS.md "Boot"), loads
the kernel of the slot it picks, leaves the boot information at
physical 729 and jumps to the kernel.
