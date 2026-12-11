#!/usr/bin/env python3
# tests/x86/enc/enc.py - tas's x86-64 encodings against the host's
# reference assembler (clang's integrated as, read back with
# objdump), byte for byte. Run by run.sh; skips when clang or
# objdump is missing.
import re, struct, subprocess, sys, os

ROOT = os.getcwd()
W = os.path.join(ROOT, "out/test-x86enc"); os.makedirs(W, exist_ok=True)

# (tas syntax, GAS syntax) pairs; one function, no labels/relocs inside
CASES = [
 ("ROLQ rax, 13", "rolq $13, %rax"),
 ("RORQ r9, 7", "rorq $7, %r9"),
 ("ROLL ecx, 3", "roll $3, %ecx"),
 ("ROLQ rdx, cl", "rolq %cl, %rdx"),
 ("RORL r8d, cl", "rorl %cl, %r8d"),
 ("RCLQ rax, 1", "rclq $1, %rax"),
 ("RCRQ rbx, cl", "rcrq %cl, %rbx"),
 ("BSWAP rax", "bswapl %eax"),
 ("BSWAPQ r12", "bswapq %r12"),
 ("ADCQ rax, rbx", "adcq %rbx, %rax"),
 ("ADCQ rax, 16(rsp)", "adcq 16(%rsp), %rax"),
 ("ADCQ 8(rdi), rsi", "adcq %rsi, 8(%rdi)"),
 ("SBBQ rdx, rcx", "sbbq %rcx, %rdx"),
 ("ADCL eax, 5", "adcl $5, %eax"),
 ("MULQ rsi", "mulq %rsi"),
 ("MULQ 24(rbp)", "mulq 24(%rbp)"),
 ("IMULQ r10", "imulq %r10"),
 ("CMOVAEQ rax, rbx", "cmovaeq %rbx, %rax"),
 ("CMOVLL eax, ecx", "cmovll %ecx, %eax"),
 ("CMOVLQ rax, 8(rdi)", "cmovlq 8(%rdi), %rax"),
 ("CMOVGEQ r9, r10", "cmovgeq %r10, %r9"),
 ("CPUID", "cpuid"),
 ("AESENC xmm0, xmm1", "aesenc %xmm1, %xmm0"),
 ("AESENC xmm3, 16(rdi)", "aesenc 16(%rdi), %xmm3"),
 ("AESENCLAST xmm0, xmm15", "aesenclast %xmm15, %xmm0"),
 ("AESDEC xmm2, xmm3", "aesdec %xmm3, %xmm2"),
 ("AESDECLAST xmm2, 32(rsi)", "aesdeclast 32(%rsi), %xmm2"),
 ("AESIMC xmm4, xmm5", "aesimc %xmm5, %xmm4"),
 ("AESKEYGENASSIST xmm1, xmm0, 1", "aeskeygenassist $1, %xmm0, %xmm1"),
 ("PCLMULQDQ xmm0, xmm1, 0", "pclmulqdq $0, %xmm1, %xmm0"),
 ("PCLMULQDQ xmm0, xmm1, 17", "pclmulqdq $17, %xmm1, %xmm0"),
 ("PCLMULQDQ xmm6, 0(rdx), 16", "pclmulqdq $16, (%rdx), %xmm6"),
 ("SHA256RNDS2 xmm1, xmm2", "sha256rnds2 %xmm2, %xmm1"),
 ("SHA256MSG1 xmm3, xmm4", "sha256msg1 %xmm4, %xmm3"),
 ("SHA256MSG2 xmm3, 48(rax)", "sha256msg2 48(%rax), %xmm3"),
 ("PSHUFB xmm0, xmm7", "pshufb %xmm7, %xmm0"),
 ("PXOR xmm0, xmm0", "pxor %xmm0, %xmm0"),
 ("PADDD xmm1, xmm2", "paddd %xmm2, %xmm1"),
 ("PADDQ xmm1, 8(rdi)", "paddq 8(%rdi), %xmm1"),
 ("PAND xmm1, xmm2", "pand %xmm2, %xmm1"),
 ("POR xmm1, xmm2", "por %xmm2, %xmm1"),
 ("PSHUFD xmm1, xmm2, 78", "pshufd $78, %xmm2, %xmm1"),
 ("PALIGNR xmm1, xmm2, 4", "palignr $4, %xmm2, %xmm1"),
 ("PUNPCKLDQ xmm1, xmm2", "punpckldq %xmm2, %xmm1"),
 ("PUNPCKHQDQ xmm1, xmm2", "punpckhqdq %xmm2, %xmm1"),
 ("MOVHLPS xmm1, xmm2", "movhlps %xmm2, %xmm1"),
 ("PSLLDQ xmm1, 4", "pslldq $4, %xmm1"),
 ("PSRLDQ xmm9, 12", "psrldq $12, %xmm9"),
 ("PSLLD xmm1, 3", "pslld $3, %xmm1"),
 ("PSRLQ xmm1, 63", "psrlq $63, %xmm1"),
 ("MOVDQA xmm0, 0(rdi)", "movdqa (%rdi), %xmm0"),
 ("MOVDQA 16(rdi), xmm0", "movdqa %xmm0, 16(%rdi)"),
 ("MOVDQA xmm5, xmm6", "movdqa %xmm6, %xmm5"),
 ("MOVDQU xmm0, 3(rsi)", "movdqu 3(%rsi), %xmm0"),
 ("MOVDQU 5(rsi), xmm12", "movdqu %xmm12, 5(%rsi)"),
 ("MOVAPS xmm1, xmm2", "movaps %xmm2, %xmm1"),
 ("MOVAPS xmm1, 32(rax)", "movaps 32(%rax), %xmm1"),
 ("MOVAPS 32(rax), xmm1", "movaps %xmm1, 32(%rax)"),
 ("MOVUPS xmm1, 32(rax)", "movups 32(%rax), %xmm1"),
]

def text_bytes_elf(path):
    out = subprocess.run(['objdump','-s','-j','.text',path],capture_output=True,text=True,check=True).stdout
    data = b''
    for line in out.splitlines():
        m = re.match(r'^\s*[0-9a-f]+ ((?:[0-9a-f]{2,8} )+)', line)
        if m: data += bytes.fromhex(m.group(1).replace(' ',''))
    if not data: raise SystemExit('no .text bytes from objdump for '+path)
    return data

tas_src = "\n        .text\n        .global _start\n_start:\n" + "".join("        %s\n"%t for t,_ in CASES) + "        RET\n"
open(W+"/f.tas","w").write(tas_src)
subprocess.run([ROOT+"/out/tas","--target=x86_64","-o",W+"/f.o",W+"/f.tas"],check=True)
subprocess.run([ROOT+"/out/tld","--target=x86_64","-b","65536","-o",W+"/f.elf",W+"/f.o"],check=True)
mine = text_bytes_elf(W+"/f.elf")

gas = "\t.text\n\t.globl f\nf:\n" + "".join("\t%s\n"%g for _,g in CASES) + "\tret\n"
open(W+"/f.s","w").write(gas)
r = subprocess.run(["clang","-target","x86_64-unknown-none","-c",W+"/f.s","-o",W+"/g.o"],capture_output=True,text=True)
if r.returncode: print(r.stderr); sys.exit(2)
ref = text_bytes_elf(W+"/g.o")

if mine == ref:
    print("OK %d cases, %d bytes identical" % (len(CASES), len(mine))); sys.exit(0)
# locate first differing instruction by assembling one at a time
print("MISMATCH whole-file (%d vs %d bytes); per-case:" % (len(mine),len(ref)))
bad=0
for t,g in CASES:
    open(W+"/o.tas","w").write("        .text\n        .global _start\n_start:\n        %s\n        RET\n"%t)
    subprocess.run([ROOT+"/out/tas","--target=x86_64","-o",W+"/o.o",W+"/o.tas"],check=True)
    subprocess.run([ROOT+"/out/tld","--target=x86_64","-b","65536","-o",W+"/o.elf",W+"/o.o"],check=True)
    m = text_bytes_elf(W+"/o.elf")[:-1]
    open(W+"/o.s","w").write("\t.text\n\t.globl f\nf:\n\t%s\n\tret\n"%g)
    subprocess.run(["clang","-target","x86_64-unknown-none","-c",W+"/o.s","-o",W+"/og.o"],check=True)
    rr = text_bytes_elf(W+"/og.o")[:-1]
    if m!=rr:
        bad+=1; print("  %-32s tas=%s clang=%s" % (t, m.hex(), rr.hex()))
print("%d/%d differ" % (bad,len(CASES)))
sys.exit(1 if bad else 0)
