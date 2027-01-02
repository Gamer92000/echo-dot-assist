/* Temporary SRAM transition. No storage or fuse operations. */
.syntax unified
.cpu cortex-a35
.arm
.section .text.start,"ax"
.global _start
_start:
    cpsid if
    /* Clean and invalidate every data/unified cache by set/way before
       disabling translation. Avoid depending on the incoming stack. */
    mrc p15, 1, r0, c0, c0, 1
    ands r3, r0, #0x07000000
    mov r3, r3, lsr #23
    mov r10, #0
    beq caches_done
cache_level:
    mov r2, r0, lsr r10
    and r2, r2, #7
    cmp r2, #2
    blt next_level
    mcr p15, 2, r10, c0, c0, 0
    isb
    mrc p15, 1, r1, c0, c0, 0
    and r2, r1, #7
    add r2, r2, #4
    ldr r4, =0x3ff
    and r4, r4, r1, lsr #3
    clz r5, r4
    ldr r7, =0x7fff
    and r7, r7, r1, lsr #13
cache_set:
    mov r9, r4
cache_way:
    orr r11, r10, r9, lsl r5
    orr r11, r11, r7, lsl r2
    mcr p15, 0, r11, c7, c14, 2
    subs r9, r9, #1
    bge cache_way
    subs r7, r7, #1
    bge cache_set
next_level:
    add r10, r10, #2
    cmp r10, r3
    blt cache_level
caches_done:
    dsb sy
    mov r0, #0
    mcr p15, 2, r0, c0, c0, 0
    mrc p15, 0, r1, c1, c0, 0
    bic r1, r1, #1
    bic r1, r1, #4
    bic r1, r1, #0x1800
    mcr p15, 0, r1, c1, c0, 0
    isb sy
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c8, c7, 0
    dsb sy
    isb sy
    /* GPT4 is used by the stock preloader's delay/time functions. */
    ldr r1, =0x10008040
    mov r2, #0
    str r2, [r1]
    str r2, [r1, #4]
    mov r2, #0x31
    str r2, [r1]
    /* Disable watchdog for an unattended read. */
    ldr r1, =0x10007000
    ldr r2, =0x22000000
    str r2, [r1]
    dsb sy
    mov r4, #0
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    ldr pc, =0x201000
    .ltorg
    /* Defense at the NFC command boundary: allow only commands needed to
       identify/read NAND and configure volatile I/O drive strength. ALE
       address cycles retain the original behavior. Never issue program,
       erase, OTP, lock/unlock or unknown NAND commands. */
    .org 0x200
    .thumb
    .thumb_func
.global nand_command_guard
nand_command_guard:
    tst r2, #2
    beq command_allowed
    cmp r1, #0x00
    beq command_allowed
    cmp r1, #0x30
    beq command_allowed
    cmp r1, #0x05
    beq command_allowed
    cmp r1, #0xe0
    beq command_allowed
    cmp r1, #0x90
    beq command_allowed
    cmp r1, #0x70
    beq command_allowed
    cmp r1, #0xff
    beq command_allowed
    cmp r1, #0xee
    beq command_allowed
    cmp r1, #0xef
    beq command_allowed
    cmp r1, #0xec
    beq command_allowed
    .ifdef WRITE_PROBE
    cmp r1, #0x80
    beq guarded_write_command
    cmp r1, #0x10
    beq guarded_write_command
    cmp r1, #0x60
    beq guarded_write_command
    cmp r1, #0xd0
    beq guarded_write_command
    .endif
    bx lr
    .ifdef WRITE_PROBE
guarded_write_command:
    ldr r12, =nand_write_armed
    ldr r12, [r12]
    ldr r3, =0x51a27c3d
    cmp r12, r3
    bne write_command_denied
    b command_allowed
write_command_denied:
    bx lr
    .endif
command_allowed:
    push {r4,r5,r6,lr}
    mov r5,r1
    ldr r3, =0x215039
    bx r3
    .ltorg
    .ifdef WRITE_PROBE
    /* A branch at each stock function entry permits exactly one main-page
       program and one eraseblock erase, and only while our reader is armed.
       The original overwritten prologue is replayed before continuation. */
    .org 0x300
    .thumb_func
.global nand_program_guard
nand_program_guard:
    ldr r12, =nand_write_armed
    ldr r12, [r12]
    ldr r3, =0x51a27c3d
    cmp r12, r3
    bne nand_write_denied
    ldr r12, [r1]
    cmp r12, #4
    bne nand_write_denied
    ldr r12, [r1, #8]
    ldr r3, =0x00dff000
    cmp r12, r3
    bne nand_write_denied
    ldr r12, [r1, #12]
    cmp r12, #0
    bne nand_write_denied
    ldr r12, [r1, #16]
    ldr r3, =0x1000
    cmp r12, r3
    bne nand_write_denied
    ldr r12, [r1, #20]
    cmp r12, #0
    bne nand_write_denied
    ldr r12, [r1, #24]
    ldr r3, =0x41010000
    cmp r12, r3
    bne nand_write_denied
    /* Original 0x213e48..0x213e4d: push.w + sub sp,#56. */
    .hword 0xe92d, 0x4ef0, 0xb08e
    ldr r12, =0x213e4f
    bx r12
nand_write_denied:
    movs r0, #30
    rsbs r0, r0, #0
    bx lr
    .ltorg

    .org 0x400
    .thumb_func
.global nand_erase_guard
nand_erase_guard:
    ldr r12, =nand_write_armed
    ldr r12, [r12]
    ldr r3, =0x51a27c3d
    cmp r12, r3
    bne nand_erase_denied
    cmp r2, #0
    bne nand_erase_denied
    ldr r12, [r1]
    cmp r12, #8
    bne nand_erase_denied
    ldr r12, [r1, #8]
    ldr r3, =0x00dc0000
    cmp r12, r3
    bne nand_erase_denied
    ldr r12, [r1, #12]
    cmp r12, #0
    bne nand_erase_denied
    ldr r12, [r1, #16]
    ldr r3, =0x40000
    cmp r12, r3
    bne nand_erase_denied
    ldr r12, [r1, #20]
    cmp r12, #0
    bne nand_erase_denied
    /* Original 0x2140cc..0x2140d1: push + mov r4,r0 + mov r6,r1. */
    .hword 0xb570, 0x4604, 0x460e
    ldr r12, =0x2140d3
    bx r12
nand_erase_denied:
    movs r0, #30
    rsbs r0, r0, #0
    bx lr
    .ltorg

    .org 0x700
.global nand_write_armed
nand_write_armed:
    .word 0
    .endif

/* RAM-only diagnostic for the 2022 TEE memcpy-return path.
 * It reads the stock tee1 header, then synthesizes body-read success in SRAM.
 * No NAND body bytes or NAND write commands are issued by this hook. */
.org 0x240
.thumb
.thumb_func
.global tee_header_ram_hook
tee_header_ram_hook:
    push {r4-r7, lr}
    cmp r0, #0
    bne header_done
    ldr r4, =one_shot_flag
    ldr r4, [r4]
    cbnz r4, header_done
    ldr r4, [r5, #4]
    ldr r12, =0x00232c00
    cmp r4, r12
    bne header_done
    ldr r4, [r5, #8]
    ldr r12, =0x00656574      /* tee\0 */
    cmp r4, r12
    bne header_done
    ldr r4, [r5, #0x28]
    ldr r12, =0x00600000
    cmp r4, r12
    bne header_done
    ldr r4, [r11, #0x20]
    ldr r12, =0x00212945
    cmp r4, r12
    bne header_done
    ldr r12, =saved_nand_callback
    str r4, [r12]
    ldr r12, =tee_body_ram_callback
    orr r12, r12, #1
    str r12, [r11, #0x20]
    ldr r12, =0x00103580
    str r12, [r5, #4]
    ldr r12, =0x00006b6c      /* lk\0\0 */
    str r12, [r5, #8]
    mov.w r12, #0xffffffff
    str r12, [r5, #0x28]
    ldr r4, =one_shot_flag
    movs r12, #1
    str r12, [r4]
header_done:
    pop {r4-r7, lr}
    mov r9, r0               /* overwritten instruction at 0x20f51c */
    cmp r0, #0               /* overwritten instruction at 0x20f51e */
    bx lr
    .ltorg

.thumb_func
.global tee_body_ram_callback
tee_body_ram_callback:
    push {r4-r7, lr}
    sub sp, #4
    mov r5, r2
    mov r6, r3
    ldr r4, =0x600
    cmp r6, r4
    bne maybe_tail
    ldr r4, =0x102
    cmp r5, r4
    bne forward_read
    /* Keep live SRAM data and signal read completion. */
    movs r0, #0
    b body_done
maybe_tail:
    ldr r4, =0x42056840
    cmp r6, r4
    bne forward_read
    cmp r5, #1
    bne forward_read
    ldr r4, =0xf10
    cmp r1, r4
    bne forward_read
    /* The reader's memcpy will copy 0xf80 bytes. Its saved PC is the last
       word, at 0x10357c, for the measured SP=0x1035e0. */
    /* Preserve the live 0x102600..0x103580 SRAM tail. */
    mov r1, r6
    ldr r2, =0x00102600
    ldr r3, =0x3e0
copy_live_tail:
    ldr r4, [r2], #4
    str r4, [r1], #4
    subs r3, #1
    bne copy_live_tail
    ldr r4, =payload_entry_root_gate + 1
    str r4, [r6, #0xf7c]
    ldr r4, =saved_nand_callback
    ldr r4, [r4]
    str r4, [r0, #0x20]
    movs r0, #0
    b body_done
forward_read:
    /* Unexpected reads retain the original read behavior. */
    ldr r4, [sp, #24]
    str r4, [sp]
    ldr r4, =saved_nand_callback
    ldr r4, [r4]
    blx r4
body_done:
    add sp, #4
    pop {r4-r7, pc}
    .ltorg

.org 0x360
.thumb_func
.global tee_payload_root_atf_hook
tee_payload_root_atf_hook:
    push {r0-r4, lr}
    ldr r4, =one_shot_flag
    ldr r4, [r4]
    cmp r4, #6
    bne no_payload_root_patch
    bl lk_root_patch
no_payload_root_patch:
    pop {r0-r4, lr}
    push {r4, lr}
    ldr r12, =0x20e315
    blx r12
    pop {r4, pc}
    .ltorg

.org 0x400
.thumb_func
lk_root_patch:
    push {r4-r7, lr}
    ldr r1, =0x41e00000
    cmp r0, r1
    bne root_patch_done
    ldr r4, =0x41e33088
    ldr r2, [r4]
    ldr r3, =0x4d555243
    cmp r2, r3
    bne root_patch_done
    ldr r2, [r4, #4]
    ldr r3, =0x00544550
    cmp r2, r3
    bne root_patch_done
    ldr r5, =0x41e115dc
    ldrh r2, [r5]
    movw r3, #0xb915
    cmp r2, r3
    bne root_patch_done
    ldr r6, =0x41e00cec
    ldr r2, [r6]
    ldr r3, =0x2010f8da
    cmp r2, r3
    bne root_patch_done
    ldr r2, [r6, #4]
    ldr r3, =0x011cf10a
    cmp r2, r3
    bne root_patch_done
    ldrh r2, [r6, #8]
    movw r3, #0x4638
    cmp r2, r3
    bne root_patch_done
    ldr r4, =0x41e239b0
    ldr r2, [r4]
    ldr r3, =0x4e524157
    cmp r2, r3
    bne root_patch_done
    ldr r2, [r4, #4]
    ldr r3, =0x3a474e49
    cmp r2, r3
    bne root_patch_done

    ldr r7, =idme_dram_flags_helper_template
    bic r7, r7, #1
    mov r1, r4
    movs r3, #17
idme_helper_copy_loop:
    ldr r2, [r7], #4
    str r2, [r1], #4
    subs r3, #1
    bne idme_helper_copy_loop

    movw r2, #0xf643
    movt r2, #0x1cb1
    str r2, [r6]
    movw r2, #0xf2c4
    movt r2, #0x1ce2
    str r2, [r6, #4]
    movw r2, #0x47e0
    strh r2, [r6, #8]
    movw r2, #0xe002
    strh r2, [r5]
    nop

    dsb sy
    mcr p15, 0, r4, c7, c10, 1
    add r1, r4, #0x20
    mcr p15, 0, r1, c7, c10, 1
    add r1, r4, #0x40
    mcr p15, 0, r1, c7, c10, 1
    mcr p15, 0, r5, c7, c10, 1
    mcr p15, 0, r6, c7, c10, 1
    dsb sy
    movs r2, #0
    mcr p15, 0, r2, c7, c5, 0
    dsb sy
    isb
root_patch_done:
    pop {r4-r7, pc}
    .ltorg

.org 0x580
.thumb_func
idme_value_redirect_template:
    movw r12, #0x39b1
    movt r12, #0x41e2
    blx r12

.org 0x600
.thumb_func
idme_dram_flags_helper_template:
    ldr.w r2, [sl, #16]
    add.w r1, sl, #28
    mov r0, r7
    ldr r3, [sl]
    ldr r12, =0x5f736f66
    cmp r3, r12
    bne idme_value_done
    ldr r3, [sl, #4]
    ldr r12, =0x67616c66
    cmp r3, r12
    bne idme_value_done
    ldrh r3, [sl, #8]
    cmp r3, #0x73
    bne idme_value_done
    ldr r1, =0x41e239ec
    movs r2, #2
idme_value_done:
    bx lr
    .ltorg
fos_flags_trial_value:
    .asciz "23"

.org 0x680
.thumb_func
.global payload_entry_root_gate
payload_entry_root_gate:
    ldr r12, =one_shot_flag
    movs r4, #6
    str r4, [r12]
    dsb sy
    movs r4, #1
    bx lr
    .ltorg

/* Builder appends sparse payload data and flag slots. */

.align 2
payload_copy_table:
    .word 0x101000, 4, payload_segment_0
    .word 0, 0, 0
payload_segment_0:
    .byte 0x01, 0x24, 0x70, 0x47
.org 0x7f0
one_shot_flag:
    .word 0
saved_nand_callback:
    .word 0
