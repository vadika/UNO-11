#ifdef __XTENSA__
// Windowed ABI. a2 = remaining budget, a3 = R, a4 = RAM, a5/a6 = I/D
// page tables at entry, a7 = NativeState. a8 = PC, low half of a9 = PS, a10 = opcode.
// a11..a14 are scratch. a15 carries the source across destination decode.
.section .iram1.pdp_run,"ax",@progbits
.align 4
.global pdpRun
.type pdpRun,@function

// a5 is the first virtual address, a6 is the host bias. Flag updates
// preserve the page length in the upper half of a9. Only a mapped RAM
// page survives within a slice. Mode changes and devices exit to C++.
.macro codeaddr miss
    sub    a12, a8, a5
    srli   a13, a9, 16
    bgeu   a12, a13, \miss
    add    a11, a6, a8
.endm

// Only an operand access supersedes the last instruction fetch on the
// panel. Every opcode reaching this macro is nonzero.
.macro busaddr addr
    s32i   \addr, a7, 8
    s16i   a10, a7, 2
.endm

// Translate a wrapped data address. a12 returns the page for write checks.
.macro dataaddr pages=a14, miss=.Lretry
    .ifc \pages,a14
    l32i   a14, a1, 12
    .endif
    extui  a11, a11, 0, 16
    srli   a12, a11, 13
    addx2  a12, a12, a12
    addx4  a12, a12, \pages
    l16ui  a13, a12, 4
    l16ui  a14, a12, 6
    sub    a13, a11, a13
    bgeu   a13, a14, \miss
    l32i   a13, a12, 0
    add    a11, a11, a13
.endm

.macro writable miss=.Lretry
    l16ui  a13, a12, 10
    bbci   a13, 2, \miss
    movi   a14, 64
    or     a13, a13, a14
    s16i   a13, a12, 10
    movi   a14, 2
    s8i    a14, a7, 15
.endm

.macro advance
    addi   a8, a8, 2
    extui  a8, a8, 0, 16
.endm

pdpRun:
    entry  a1, 32
    l16ui  a8, a3, 14
    l16ui  a9, a7, 24
    bbsi   a8, 0, .Lmiss
    s32i   a5, a1, 4
    s32i   a6, a1, 12
.Lpage:
    srli   a12, a8, 13
    addx2  a12, a12, a12
    addx4  a12, a12, a5
    l16ui  a5, a12, 4
    l16ui  a13, a12, 6
    l32i   a6, a12, 0
    sub    a11, a8, a5
    bgeu   a11, a13, .Lmiss
    slli   a13, a13, 16
    extui  a9, a9, 0, 16
    or     a9, a9, a13
    add    a6, a4, a6
    add    a11, a6, a8
    j      .Lmapped
.Lunsigned:
    extui  a11, a10, 8, 3
    // BPL/BMI, BHI/BLOS, BVC/BVS and BCC/BCS.
    srli   a12, a9, 3
    bltui  a11, 2, 1f
    srli   a12, a9, 2
    or     a12, a12, a9
    bltui  a11, 4, 1f
    srli   a12, a9, 1
    bltui  a11, 6, 1f
    mov    a12, a9
1:  xor    a12, a12, a11
    bbci   a12, 0, .Ltake
    j      .Lnext

.LotherBranch:
    bgeui  a11, 8, .Lspecial
    // BGE/BLT use N xor V. BGT/BLE test Z as well.
    srli   a12, a9, 2
    xor    a13, a12, a9
    srli   a13, a13, 1
    bbci   a11, 1, 2f
    or     a13, a12, a13
2:  xor    a13, a13, a11
    bbci   a13, 0, .Ltake
    j      .Lnext

// Bit 11 separates high branches from single-operand and call opcodes.
.Lspecial:
    bbci   a10, 11, .Lunsigned
    extui  a12, a10, 9, 3
    beqi   a12, 5, .Ldest
    beqi   a12, 6, .Lgroup6
    bbsi   a10, 15, 1f
    bnei   a12, 4, 1f
    extui  a12, a10, 6, 3
    bnei   a12, 6, .Ltarget
1:  j      .Lexit
.LregByte:
    sext   a15, a15, 7
    j      .LregStore
.Lrefill:
    l32i   a5, a1, 4
    j      .Lpage
    // Keep the entry to the branch loop on an instruction fetch boundary.
    .align 4
.Lbranch:
    srli   a11, a10, 8
    beqi   a11, 1, .Ltake
    bgeui  a11, 4, .LotherBranch
    beqz   a11, .Lcontrol
    // BNE and BEQ take the branch when bit 8 matches Z.
    srli   a12, a9, 2
    xor    a12, a12, a11
    bbsi   a12, 0, .Lnext
.Ltake:
    sext   a11, a10, 7
    addx2  a8, a11, a8
    extui  a8, a8, 0, 16
.Lnext:
    addi   a2, a2, -1
    beqz   a2, .Lexit
    codeaddr .Lrefill
.Lmapped:
    l16ui  a10, a11, 0
    // Zero-extended PC and opcode also clear operand and MMR1 delta.
    s32i   a8, a7, 0
    advance
    s32i   a10, a7, 4
    extui  a11, a10, 12, 3
    beqz   a11, .Lbranch
    bgeui  a11, 3, .Lother
    // MOV, CMP and their byte variants share both addressing paths.
.Lsource:
    extui  a11, a10, 6, 6
    bgeui  a11, 8, .Lload
    beqi   a11, 7, .Lexit
    addx2  a12, a11, a3
    l16ui  a15, a12, 0
.Ldest:
    extui  a12, a10, 0, 6
    bgeui  a12, 8, .LmemDst
    beqi   a12, 7, .Lexit
.Lregdest:
    addx2  a12, a12, a3
    extui  a11, a10, 12, 3
.Lregop:
    bnei   a11, 1, 1f
    bbsi   a10, 15, .LregByte
.LregStore:
    s16i   a15, a12, 0
.Lmovflags:
    movi   a11, -15
    and    a9, a9, a11
.Lnz:
    extui  a11, a15, 15, 1
    slli   a11, a11, 3
    movi   a12, 4
    moveqz a11, a12, a15
    or     a9, a9, a11
    j      .Lnext

// Carry is the bit shifted out. V is the new sign XOR carry.
1:  l16ui  a13, a12, 0
    j      .Lbinary

.Lmiss:
    neg    a2, a2
.Lexit:
    s16i   a9, a7, 24
    s16i   a8, a3, 14
    retw

// BIT and BITB share the read-only operand path.
// Decode SUB as internal group 7 so bit 15 still selects byte size.
.Lother:
    beqi   a11, 7, .Lsob
    bbci   a10, 15, .Lsource
    beqi   a11, 3, .Lsource
    beqi   a11, 6, .Lsub
    j      .Lexit

.LmemDst:
    j      .Lmemory
    .align 4
.Lload:
    // Immediate source is an instruction-space word.
    addi   a12, a11, -23
    bnez   a12, .LsrcAddr
    codeaddr .Lexit
    l16ui  a15, a11, 0
    extui  a12, a10, 0, 6
    beqi   a12, 7, .Lexit
    advance
    bgeui  a12, 8, .LmemDst
    sub    a11, a11, a4
    busaddr a11
    s16i   a15, a7, 12
    addx2  a12, a12, a3
    extui  a11, a10, 12, 3
    bnei   a11, 2, .Lregop
    l16ui  a13, a12, 0
    j      .Lcmp

.Lsub:
    movi   a12, 9
    slli   a12, a12, 12
    xor    a10, a10, a12
    j      .Lsource

.Lsob:
    bbsi   a10, 15, .Lexit
    extui  a11, a10, 9, 3
    beqz   a11, .Leis
    bltui  a11, 4, .Leis
    beqi   a11, 4, .Lxor
    bnei   a11, 7, .Lexit
    extui  a11, a10, 6, 3
    beqi   a11, 7, .Lexit
    addx2  a11, a11, a3
    l16ui  a12, a11, 0
    addi   a12, a12, -1
    s16i   a12, a11, 0
    beqz   a12, .Lnext
    extui  a11, a10, 0, 6
    add    a11, a11, a11
    sub    a8, a8, a11
    extui  a8, a8, 0, 16
    j      .Lnext

// XOR Rn,Rm preserves carry. PC and memory destinations use execute().
.Lxor:
    extui  a12, a10, 0, 6
    bgeui  a12, 8, .Lexit
    beqi   a12, 7, .Lexit
    extui  a11, a10, 6, 3
    beqi   a11, 7, .Lexit
    addx2  a12, a12, a3
    addx2  a11, a11, a3
    l16ui  a13, a12, 0
    l16ui  a15, a11, 0
    xor    a15, a15, a13
    j      .LregStore

// JMP and JSR resolve their target before modifying the stack or link.
.Lcontrol:
    extui  a12, a10, 6, 2
    beqi   a12, 1, .Ltarget
    beqi   a12, 3, .LcontrolSwap
    srli   a12, a10, 3
    addi   a12, a12, -16
    bnez   a12, .Lcodes
    // RTS PC pops the target. For other links restore the saved register
    // only after checking that the branch can stay in the native loop.
    l16ui  a11, a3, 12
    bbsi   a11, 0, .LcontrolExit
    dataaddr a14, .LcontrolExit
    add    a12, a4, a11
    l16ui  a15, a12, 0
    extui  a13, a10, 0, 3
    mov    a14, a15
    beqi   a13, 7, 1f
    beqi   a13, 6, .LcontrolExit
    addx2  a12, a13, a3
    l16ui  a15, a12, 0
1:  bbsi   a15, 0, .LcontrolExit
    beqi   a13, 7, 2f
    s16i   a14, a12, 0
2:  busaddr a11
    s16i   a14, a7, 12
    l16ui  a12, a3, 12
    addi   a12, a12, 2
    s16i   a12, a3, 12
    j      .Ljump
.LcontrolSwap:
    j      .Ldest
.LcontrolExit:
    j      .Lexit
.Ltarget:
    extui  a11, a10, 3, 3
    bnei   a11, 1, 1f
    extui  a11, a10, 0, 3
    beqi   a11, 7, .LcontrolExit
    addx2  a11, a11, a3
    l16ui  a15, a11, 0
    j      .Llink
1:  bgeui  a11, 6, 2f
    extui  a11, a10, 0, 6
    addi   a11, a11, -31
    bnez   a11, .LcontrolExit
2:  codeaddr .LcontrolExit
    l16ui  a15, a11, 0
    advance
    // A JMP leaves the extension word on the bus. JSR ends with a push.
    bbsi   a10, 11, 3f
    sub    a11, a11, a4
    busaddr a11
    s16i   a15, a7, 12
3:  bbci   a10, 5, .Llink
    extui  a11, a10, 0, 3
    addx2  a12, a11, a3
    l16ui  a12, a12, 0
    bnei   a11, 7, 4f
    mov    a12, a8
4:  add    a15, a15, a12
    extui  a15, a15, 0, 16
    bbci   a10, 3, .Llink
    // Indexed deferred targets dereference a word in data space.
    mov    a11, a15
    bbsi   a11, 0, .Lretry
    dataaddr
    add    a12, a4, a11
    l16ui  a15, a12, 0
    busaddr a11
    s16i   a15, a7, 12
.Llink:
    bbsi   a15, 0, .LlinkRetry
    bbci   a10, 11, .Ljump
    l16ui  a11, a3, 12
    bbsi   a11, 0, .LlinkRetry
    addi   a11, a11, -2
    dataaddr a14, .LlinkRetry
    writable .LlinkRetry
    l16ui  a12, a3, 12
    addi   a12, a12, -2
    s16i   a12, a3, 12
    movi   a12, -10           // MMR1: (-2 << 3) | R6
    s8i    a12, a7, 6
    extui  a13, a10, 6, 3
    mov    a14, a8
    beqi   a13, 7, 5f
    addx2  a13, a13, a3
    l16ui  a14, a13, 0
    s16i   a8, a13, 0
5:  busaddr a11
    s16i   a14, a7, 12
    add    a12, a4, a11
    s16i   a14, a12, 0
.Ljump:
    mov    a8, a15
    j      .Lnext

.LlinkRetry:
    j      .Lretry
.Lcodes:
    beqi   a12, 3, .Lspl
    srli   a11, a10, 5
    addi   a11, a11, -5
    bnez   a11, .Lexit
    // Clear or set any combination of NZVC, including CLC and SEC.
    extui  a11, a10, 0, 4
    bbsi   a10, 4, 1f
    movi   a12, -1
    xor    a11, a11, a12
    and    a9, a9, a11
    j      .Lnext
1:  or     a9, a9, a11
    j      .Lnext
.Lspl:
    l32i   a11, a7, 28
    beqz   a11, .Lexit
    extui  a12, a10, 0, 3
    movi   a11, -225
    slli   a12, a12, 5
    and    a9, a9, a11
    or     a9, a9, a12
    j      .Lnext

// Apply address updates in operand order so aliases see the new value.
// MMR1 doubles as the undo log until all RAM and protection checks pass.
.macro operand shift, start
    // Keep the uncommon modes before the entry so that (Rn)+ falls
    // through to the RAM access and bounds failures use short branches.
.Lpointer\@:
    bbsi   a11, 0, .Lfault\@
    dataaddr a14, .Lfault\@
    add    a11, a4, a11
    l16ui  a11, a11, 0
    j      .Lmap\@
    .align 4
.Labsolute\@:
    .if \shift
    beqi   a12, 1, .LpcSource
    .endif
    bnei   a12, 3, .Lfault\@
.Lindex\@:
    codeaddr .Lfault\@
    l16ui  a11, a11, 0
    .ifeq \shift
.LdstIndex:
    .endif
    advance
    bbci   a10, (\shift+5), .Lmap\@
    extui  a13, a10, \shift, 3
    addx2  a12, a13, a3
    l16ui  a12, a12, 0
    bnei   a13, 7, 1f
    mov    a12, a8
1:  add    a11, a11, a12
    bbsi   a10, (\shift+3), .Lpointer\@
    j      .Lmap\@
.Lbyte\@:
    // The stack pointer and deferred pointers always step by a word.
    beqi   a13, 6, .Lstep\@
    bbsi   a10, (\shift+3), .Lstep\@
    movi   a12, 1
    j      .Lstep\@
.Ldec\@:
    sub    a11, a11, a12
    s16i   a11, a14, 0
    neg    a12, a12
    addx8  a13, a12, a13
    j      .Lrecord\@
.Lfault\@:
    j      .Lretry
.Lio\@:
    movi   a14, \shift
    j      .Lpsw
    .align 4
\start:
    extui  a12, a10, (\shift+3), 3
    bgeui  a12, 6, .Lindex\@
    extui  a13, a10, \shift, 3
    beqi   a13, 7, .Labsolute\@
    addx2  a14, a13, a3
    l16ui  a11, a14, 0
    beqi   a12, 1, .Lmap\@
    movi   a12, 2
    bbsi   a10, 15, .Lbyte\@
.Lstep\@:
    bbsi   a10, (\shift+5), .Ldec\@
    addx8  a13, a12, a13
    add    a12, a11, a12
    s16i   a12, a14, 0
.Lrecord\@:
    .if \shift
    s8i    a13, a7, 6
    .else
    l16ui  a12, a7, 6
    addi   a14, a7, 1
    moveqz a14, a7, a12
    s8i    a13, a14, 6
    .endif
    bbci   a10, (\shift+3), .Lmap\@
    j      .Lpointer\@
    .align 4
.Lmap\@:
    bbsi   a10, 15, 2f
    bbsi   a11, 0, .Lfault\@
2:  dataaddr a14, .Lio\@
.endm

// ROR, ROL, ASR and ASL use the ordinary read/modify/write path.
    .align 4
.Lgroup6:
    extui  a11, a10, 6, 3
    bltui  a11, 4, .Ldest
    beqi   a11, 5, .Lprevious
    beqi   a11, 6, .Lprevious
    bnei   a11, 7, .LprevExit
    bbsi   a10, 15, .LprevExit
    // SXT has the same write and NZVC result as MOV of the sign mask.
    extui  a15, a9, 3, 1
    neg    a15, a15
    movi   a11, 1
    slli   a11, a11, 12
    or     a10, a10, a11
    j      .Ldest
.LprevExit:
    j      .Lexit

// MFPI/MFPD and MTPI/MTPD transfer between two independently mapped
// words. Check both addresses before committing a stack or register change.
.Lprevious:
    extui  a12, a10, 3, 3
    extui  a13, a10, 0, 3
    bgeui  a13, 6, .LprevExit
    addx2  a11, a13, a3
    l16ui  a11, a11, 0
    bbsi   a11, 0, .LprevExit
    beqi   a12, 1, 1f
    bnei   a12, 2, .LprevExit
1:  l32i   a15, a7, 16
    bbsi   a10, 15, 2f
    // MFPI in user mode with previous mode user also uses data space.
    bbci   a10, 6, 3f
    bbci   a9, 15, 3f
    l32i   a12, a1, 4
    bne    a12, a15, 3f
2:  l32i   a15, a7, 20
3:  dataaddr a15
    mov    a15, a11
    s32i   a12, a1, 8
    l16ui  a11, a3, 12
    bbsi   a11, 0, .Lexit
    bbci   a10, 6, 4f
    addi   a11, a11, -2
4:  dataaddr
    bbsi   a10, 6, 5f
    mov    a14, a11
    mov    a11, a15
    mov    a15, a14
    l32i   a12, a1, 8
5:  writable
    add    a15, a15, a4
    l16ui  a15, a15, 0
    busaddr a11
    s16i   a15, a7, 12
    add    a11, a11, a4
    s16i   a15, a11, 0
    l16ui  a12, a3, 12
    addi   a12, a12, 2
    bbci   a10, 6, 6f
    addi   a12, a12, -4
6:  s16i   a12, a3, 12
    bbci   a10, 4, .Lmovflags
    extui  a13, a10, 0, 3
    addx2  a12, a13, a3
    l16ui  a11, a12, 0
    addi   a13, a13, 16
    addi   a11, a11, 2
    s16i   a13, a7, 6
    s16i   a11, a12, 0
    j      .Lmovflags

.Lretry:
    l16ui  a8, a7, 0
    advance
    l16ui  a11, a7, 6
    beqz   a11, .Lexit
    // Undo either or both signed steps before C++ replays the fault.
1:  extui  a12, a11, 0, 3
    addx2  a12, a12, a3
    l16ui  a13, a12, 0
    sext   a14, a11, 7
    srai   a14, a14, 3
    srli   a11, a11, 8
    sub    a13, a13, a14
    s16i   a13, a12, 0
    bnez   a11, 1b
    s16i   a11, a7, 6
    j      .Lexit

.LpcSource:
    // (PC) reads I-space without consuming the word. An indexed
    // destination can use that same word as its displacement.
    codeaddr .Lretry
    extui  a12, a10, 3, 3
    bltui  a12, 6, 1f
    l16ui  a15, a11, 0
    mov    a11, a15
    j      .LdstIndex
1:  sub    a11, a11, a4
    j      .LreadSource
    operand 6, .LsrcAddr
.LreadSource:
    // The front panel sees the full aligned word even for byte reads.
    movi   a13, -2
    and    a13, a13, a11
    add    a14, a13, a4
    extui  a12, a10, 0, 6
    l16ui  a15, a14, 0
    beqi   a12, 7, .Lreplay
    bgeui  a12, 8, 1f
    busaddr a13
    s16i   a15, a7, 12
    bbci   a11, 0, .Lregdest
    srli   a15, a15, 8
    j      .Lregdest
1:  bbci   a11, 0, .Lmemory
    srli   a15, a15, 8

.Lmemory:
    // CMP Rn,#constant reads its second operand from instruction space.
    addi   a12, a12, -23
    bnez   a12, .LdstAddr
    extui  a11, a10, 12, 3
    bnei   a11, 2, .Lreplay
    codeaddr .Lreplay
    sub    a11, a11, a4
    advance
    j      .LreadOnly
.Lreplay:
    j      .Lretry
    operand 0, .LdstAddr
    extui  a13, a10, 12, 3
    srli   a14, a13, 1
    beqi   a14, 1, .LreadOnly
    bnez   a13, 2f
    extui  a13, a10, 6, 3
    beqi   a13, 7, .LreadOnly
2:  writable
    busaddr a11
    add    a12, a11, a4
    extui  a11, a10, 12, 3
    bnei   a11, 1, 3f
    bbsi   a10, 15, 4f
    s16i   a15, a12, 0
    s16i   a15, a7, 12
    j      .Lmovflags
    .align 4
4:  extui  a15, a15, 0, 8
    s8i    a15, a12, 0
    s16i   a15, a7, 12
    sext   a15, a15, 7
    j      .Lmovflags
3:  bbsi   a10, 15, 5f
    l16ui  a13, a12, 0
    j      .Lbinary
5:  l8ui   a13, a12, 0
    j      .Lbinary

.Lcmp:
    bbsi   a10, 15, .LcmpByte
1:  sub    a14, a15, a13
    xor    a11, a15, a13
    xor    a12, a15, a14
    and    a11, a11, a12
    extui  a11, a11, 15, 1
    extui  a13, a14, 16, 1
    addx2  a11, a11, a13
    extui  a13, a14, 15, 1
    addx8  a11, a13, a11
    // Equal operands are the only way the full difference can be zero.
    movi   a13, 4
    moveqz a11, a13, a14
    movi   a13, -16
    and    a9, a9, a13
    or     a9, a9, a11
    j      .Lnext
.LcmpByte:
    slli   a13, a13, 8
    extui  a13, a13, 0, 16
    slli   a15, a15, 8
    extui  a15, a15, 0, 16
    j      1b

.LreadOnly:
    // Record the aligned bus word before extracting a byte.
    mov    a12, a11
    movi   a11, -2
    and    a11, a12, a11
    busaddr a11
    add    a11, a11, a4
    l16ui  a13, a11, 0
    s16i   a13, a7, 12
    bbci   a12, 0, 1f
    srli   a13, a13, 8
1:  extui  a11, a10, 12, 3

// a12 points to the destination for writes, a13 holds its previous value.
.Lbinary:
    beqz   a11, .Lunary
    beqi   a11, 2, .Lcmp
    bgeui  a11, 6, .Larithmetic
    movi   a14, -15
    and    a9, a9, a14
    bnei   a11, 3, 1f
    and    a15, a15, a13
    bbci   a10, 15, 2f
    sext   a15, a15, 7
2:  j      .Lnz
1:  bnei   a11, 4, 2f
    movi   a14, -1
    xor    a15, a15, a14
    and    a15, a15, a13
    j      .Lput
2:  or     a15, a15, a13
    j      .Lput

// Align byte operands to bit 15 to share the word overflow and sign tests.
.Lunary:
    bbsi   a10, 10, .Lrotate
    movi   a14, 1
    bbci   a10, 15, 1f
    slli   a13, a13, 8
    extui  a13, a13, 0, 16
    slli   a14, a14, 8
1:  extui  a11, a10, 6, 3
    beqi   a11, 7, .Ltest
    beqz   a11, .Lclear
    beqi   a11, 1, .Lcom
    beqi   a11, 3, .Ldec
    beqi   a11, 4, .Lneg
    beqi   a11, 6, .Lsbc
    bnei   a11, 5, .Linc
    bbsi   a9, 0, .Linc
    movi   a14, 0
.Linc:
    add    a15, a13, a14
    xor    a14, a13, a15
    and    a14, a14, a15
    bnei   a11, 5, .Loverflow
.Lcarry:
    // Bit 16 is the carry for addition and the borrow for subtraction.
    movi   a11, -2
    and    a9, a9, a11
    extui  a11, a15, 16, 1
    or     a9, a9, a11
    j      .Loverflow
.Lcom:
    movi   a14, -1
    xor    a15, a13, a14
    movi   a14, 0
    j      .Lcarry
.Lneg:
    neg    a15, a13
    // Only the most negative operand stays negative after negation.
    and    a14, a13, a15
    j      .Lcarry
.Lsbc:
    bbsi   a9, 0, .Ldec
    movi   a14, 0
.Ldec:
    bbci   a10, 11, .Lswap
    sub    a15, a13, a14
    xor    a14, a13, a15
    and    a14, a14, a13
    beqi   a11, 6, .Lcarry
.Loverflow:
    movi   a11, -15
    and    a9, a9, a11
    extui  a14, a14, 15, 1
    addx2  a9, a14, a9
    extui  a15, a15, 0, 16
    bbci   a10, 15, .Lput
    srli   a15, a15, 8
    j      .Lput
.Lswap:
    // SWAB writes a word but NZ describe only the new low byte.
    srli   a15, a13, 8
    slli   a13, a13, 8
    or     a13, a13, a15
    s16i   a13, a12, 0
    extui  a11, a10, 0, 6
    bltui  a11, 8, 1f
    s16i   a13, a7, 12
1:  sext   a15, a15, 7
    movi   a11, -16
    and    a9, a9, a11
    j      .Lnz
.Lclear:
    movi   a15, 0
    movi   a11, -16
    and    a9, a9, a11
    j      .Lput
.Ltest:
    mov    a15, a13
    movi   a11, -16
    and    a9, a9, a11
    j      .Lnz

.Larithmetic:
    beqi   a11, 6, 1f
    sub    a14, a13, a15
    xor    a11, a15, a13
    j      2f
1:  add    a14, a13, a15
    xor    a11, a15, a14
2:  xor    a13, a13, a14
    and    a11, a11, a13
    extui  a11, a11, 15, 1
    extui  a13, a14, 16, 1
    addx2  a11, a11, a13
    movi   a13, -16
    and    a9, a9, a13
    or     a9, a9, a11
    extui  a15, a14, 0, 16

// Byte writes to a register preserve its upper half, except for MOVB.
.Lput:
    extui  a11, a10, 0, 6
    bbsi   a10, 15, 1f
    s16i   a15, a12, 0
    bltui  a11, 8, .Lnz
    s16i   a15, a7, 12
    j      .Lnz
    .align 4
1:  s8i    a15, a12, 0
    bltui  a11, 8, 2f
    s16i   a15, a7, 12
2:  sext   a15, a15, 7
    j      .Lnz

.Lrotate:
    bbci   a10, 15, 1f
    extui  a13, a13, 0, 8
1:  bbsi   a10, 6, .Lleft
    extui  a14, a13, 0, 1
    srli   a15, a13, 1
    movi   a11, 1
    bbsi   a10, 15, 2f
    slli   a11, a11, 15
    j      3f
2:  slli   a11, a11, 7
3:  bbci   a10, 7, 4f
    and    a13, a13, a11
    or     a15, a15, a13
    j      .LshiftFlags
4:  bbci   a9, 0, .LshiftFlags
    or     a15, a15, a11
    j      .LshiftFlags
.Lleft:
    add    a15, a13, a13
    bbsi   a10, 7, 1f
    extui  a11, a9, 0, 1
    or     a15, a15, a11
1:  bbsi   a10, 15, 2f
    extui  a14, a15, 16, 1
    extui  a15, a15, 0, 16
    j      .LshiftFlags
2:  extui  a14, a15, 8, 1
    extui  a15, a15, 0, 8
.LshiftFlags:
    extui  a11, a15, 15, 1
    bbci   a10, 15, 1f
    extui  a11, a15, 7, 1
1:  xor    a11, a11, a14
    movi   a13, -16
    and    a9, a9, a13
    addx2  a11, a11, a14
    or     a9, a9, a11
    j      .Lput

// MUL, DIV, ASH and ASHC share register and immediate source decoding.
.LeisExit:
    j      .Lexit
.Leis:
    extui  a12, a10, 6, 3
    beqi   a12, 7, .LeisExit
    beqz   a11, .LcheckPair
    bbci   a10, 9, 1f
    bbsi   a12, 0, .LeisExit
.LcheckPair:
    beqi   a12, 6, .LeisExit
1:  extui  a11, a10, 0, 6
    bltui  a11, 8, 2f
    addi   a11, a11, -23
    bnez   a11, .LeisExit
    codeaddr .LeisExit
    sub    a12, a11, a4
    busaddr a12
    l16ui  a11, a11, 0
    s16i   a11, a7, 12
    advance
    j      3f
2:  beqi   a11, 7, .LeisExit
    addx2  a11, a11, a3
    l16ui  a11, a11, 0
3:  extui  a12, a10, 6, 3
    addx2  a12, a12, a3
    l16ui  a15, a12, 0
    bbci   a10, 10, .Lmul
    // Left-align shift operands so the sign bit always occupies bit 31.
    slli   a15, a15, 16
    bbci   a10, 9, 4f
    l16ui  a13, a12, 2
    or     a15, a15, a13
4:  movi   a13, -16
    and    a9, a9, a13
    slli   a11, a11, 26
    srai   a11, a11, 26
    beqz   a11, .LeisStore
    bltz   a11, .LeisRight
    // SSL also sets the complementary count for extracting carry.
    ssl    a11
    srl    a13, a15
    extui  a13, a13, 0, 1
    or     a9, a9, a13
    sll    a14, a15
    ssr    a11
    sra    a13, a14
    beq    a13, a15, 5f
    addi   a9, a9, 2
5:  mov    a15, a14
    j      .LeisStore
.LeisRight:
    // Shift n-1 first, including the -32 case. Sign-extend a word
    // before shifting so counts greater than 16 repeat its sign.
    neg    a11, a11
    addi   a11, a11, -1
    bbsi   a10, 9, 1f
    srai   a15, a15, 16
1:  ssr    a11
    sra    a15, a15
    extui  a13, a15, 0, 1
    or     a9, a9, a13
    srai   a15, a15, 1
    bbsi   a10, 9, .LeisStore
    slli   a15, a15, 16
.LeisStore:
    // For pairs the sign is in the high word, zero tests both halves.
    srli   a11, a15, 16
    s16i   a11, a12, 0
    bbsi   a10, 9, 1f
    mov    a15, a11
    j      .Lnz
1:  s16i   a15, a12, 2
.LpairFlags:
    extui  a11, a11, 15, 1
    slli   a11, a11, 3
    movi   a14, 4
    moveqz a11, a14, a15
    or     a9, a9, a11
    j      .Lnext

.Lmul:
    bbsi   a10, 9, .Ldiv
    // C indicates a product outside the signed 16-bit range. Odd
    // destinations keep only the low word, but NZ uses all 32 bits.
    mul16s a15, a15, a11
    movi   a14, -16
    and    a9, a9, a14
    sext   a13, a15, 15
    beq    a13, a15, 1f
    addi   a9, a9, 1
1:  srli   a11, a15, 16
    bbsi   a10, 6, 2f
    s16i   a11, a12, 0
    addi   a12, a12, 2
2:  s16i   a15, a12, 0
    j      .LpairFlags

.Ldiv:
    movi   a13, -16
    and    a9, a9, a13
    beqz   a11, 1f
    sext   a11, a11, 15
    l16ui  a13, a12, 2
    slli   a15, a15, 16
    or     a13, a15, a13
    quos   a15, a13, a11
    sext   a14, a15, 15
    bne    a14, a15, 2f
    mull   a11, a15, a11
    sub    a13, a13, a11
    s16i   a15, a12, 0
    s16i   a13, a12, 2
    j      .Lnz
1:  addi   a9, a9, 1
2:  addi   a9, a9, 2
    j      .Lnext

// Only final operand misses reach here, with the virtual address in
// a11, its page in a12 and the source/destination shift in a14.
    .align 4
.Lpsw:
    l32i   a13, a7, 28
    beqz   a13, .LpswMiss
    l32i   a13, a12, 0
    add    a11, a11, a13
    movi   a13, 1
    slli   a13, a13, 22
    addi   a13, a13, -2
    bne    a11, a13, .LpswMiss
    // Require a full, upward, readable mapping to physical 017777776.
    l16ui  a13, a12, 10
    bbci   a13, 1, .LpswMiss
    bbsi   a13, 3, .LpswMiss
    extui  a13, a13, 8, 7
    addi   a13, a13, -127
    bnez   a13, .LpswMiss
    beqz   a14, .LpswWrite
    extui  a13, a10, 12, 3
    bnei   a13, 1, .LpswMiss
    extui  a12, a10, 0, 6
    beqi   a12, 7, .LpswMiss
    extui  a15, a9, 0, 16
    bgeui  a12, 8, 1f
    busaddr a11
    s16i   a15, a7, 12
    j      .Lregdest
1:  j      .Lmemory
.LpswMiss:
    j      .Lretry
.LpswWrite:
    // MOV and BIS can restore or raise IPL. A change to either mode
    // needs switchmode() and new page tables, so replay it in C++.
    srli   a13, a10, 12
    beqi   a13, 1, 1f
    bnei   a13, 5, .LpswMiss
    or     a15, a15, a9
1:  xor    a13, a15, a9
    extui  a13, a13, 12, 4
    bnez   a13, .LpswMiss
    writable
    busaddr a11
    s16i   a15, a7, 12
    l32i   a12, a7, 28
    l16ui  a13, a3, 12
    s16i   a13, a12, 0
    extui  a15, a15, 0, 16
    extui  a13, a9, 0, 16
    xor    a9, a9, a13
    or     a9, a9, a15
    j      .Lnext

.size pdpRun, .-pdpRun
#endif
