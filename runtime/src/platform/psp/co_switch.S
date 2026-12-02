/* PSP Allegrex o32, single-float ABI. A switch obeys a normal call's
 * preservation rules, plus FCSR so guest rounding state follows each fiber. */
.set noreorder
.macro boot_phase phase
#ifdef MKW_PSP_BOOT_SAMPLER
    lui $t1,%hi(g_pspFiberSwitchPhase)
    li $t2,\phase
    sw $t2,%lo(g_pspFiberSwitchPhase)($t1)
#endif
.endm
.text
.align 2
.globl mkw_psp_co_switch
.ent mkw_psp_co_switch
mkw_psp_co_switch:
    boot_phase 1 /* entered on source stack */
    addiu $sp,$sp,-96
    sw $s0,0($sp)
    sw $s1,4($sp)
    sw $s2,8($sp)
    sw $s3,12($sp)
    sw $s4,16($sp)
    sw $s5,20($sp)
    sw $s6,24($sp)
    sw $s7,28($sp)
    sw $fp,32($sp)
    sw $gp,36($sp)
    sw $ra,40($sp)
    cfc1 $t0,$31
    sw $t0,44($sp)
    swc1 $f20,48($sp)
    swc1 $f21,52($sp)
    swc1 $f22,56($sp)
    swc1 $f23,60($sp)
    swc1 $f24,64($sp)
    swc1 $f25,68($sp)
    swc1 $f26,72($sp)
    swc1 $f27,76($sp)
    swc1 $f28,80($sp)
    swc1 $f29,84($sp)
    swc1 $f30,88($sp)
    swc1 $f31,92($sp)
    sw $sp,0($a0)
    boot_phase 2 /* source state saved */
    move $sp,$a1
    boot_phase 3 /* alternate stack installed */
    lw $s0,0($sp)
    lw $s1,4($sp)
    lw $s2,8($sp)
    lw $s3,12($sp)
    lw $s4,16($sp)
    lw $s5,20($sp)
    lw $s6,24($sp)
    lw $s7,28($sp)
    lw $fp,32($sp)
    lw $gp,36($sp)
    lw $ra,40($sp)
    lw $t0,44($sp)
    lwc1 $f20,48($sp)
    lwc1 $f21,52($sp)
    lwc1 $f22,56($sp)
    lwc1 $f23,60($sp)
    lwc1 $f24,64($sp)
    lwc1 $f25,68($sp)
    lwc1 $f26,72($sp)
    lwc1 $f27,76($sp)
    lwc1 $f28,80($sp)
    lwc1 $f29,84($sp)
    lwc1 $f30,88($sp)
    lwc1 $f31,92($sp)
    /* Restore controls and accumulated flags without replaying a stale
     * exception cause from the previous execution of this fiber. */
    ins $t0,$zero,12,6
    boot_phase 4 /* alternate registers restored */
    ctc1 $t0,$31
    boot_phase 5 /* FCSR restored, about to jump */
    jr $ra
     addiu $sp,$sp,96
.end mkw_psp_co_switch

.globl mkw_psp_co_init
.ent mkw_psp_co_init
mkw_psp_co_init:
    addiu $v0,$a0,-96
    move $t0,$v0
1:
    sw $zero,0($t0)
    addiu $t0,$t0,4
    bne $t0,$a0,1b
     nop
    sw $a1,0($v0)
    sw $a2,4($v0)
    sw $gp,36($v0)
    lui $t0,%hi(.Lentry)
    addiu $t0,$t0,%lo(.Lentry)
    sw $t0,40($v0)
    cfc1 $t0,$31
    ins $t0,$zero,12,6
    jr $ra
     sw $t0,44($v0)
.end mkw_psp_co_init

.Lentry:
    boot_phase 6 /* reached new fiber entry before any C call */
    addiu $sp,$sp,-16 /* o32 outgoing argument area */
    boot_phase 7 /* about to call the C entry on the alternate stack */
    move $t9,$s0
    jalr $t9
     move $a0,$s1
    break 0 /* Guest scheduler must switch away instead of returning. */

#ifdef MKW_PSP_BOOT_SAMPLER
.globl mkw_psp_co_probe_entry
.ent mkw_psp_co_probe_entry
mkw_psp_co_probe_entry:
    li $t0,1
    sw $t0,0($s1)
    lw $a1,0($s0)
    addiu $sp,$sp,-16
    j mkw_psp_co_switch
     move $a0,$sp
.end mkw_psp_co_probe_entry
#endif
