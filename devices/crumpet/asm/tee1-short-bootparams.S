/* Crumpet 2022 TEE loader research candidate. Never deploy without a
 * complete RAM boot test and an occupied-block restoration test. */
.syntax unified
.cpu cortex-a35
.thumb
.section .text,"ax"
.global _start
.thumb_func
_start:
    cpsid if
    ldr sp, =0x00102100
    ldr r7, =0x11005000
    movs r6, #64
    strb r6, [r7]
    movs r6, #69             /* UART @E: candidate payload entered */
    strb r6, [r7]
    movs r6, #10
    strb r6, [r7]

    /* The copied TEE body replaced preloader BSS. Recreate the NAND block
       device using the stock 2022 initializer, after clearing its list. */
    ldr r4, =0x00102188
    movs r5, #0
    str r5, [r4]
    ldr r12, =0x00212f25
    blx r12
    cmp r0, #0
    bne fail

    /* The installed tee2 remains signed and unmodified on NAND. */
    ldr r0, =tee2_name
    ldr r1, =0x001086ec
    ldr r2, =tee_load_addr
    movs r3, #0
    ldr r4, =tee_loaded_size
    str r4, [sp]
    ldr r12, =0x0020e1c5
    blx r12
    cmp r0, #0
    bne fail

    /* Rebuild the 2022 boot tags and BL31 parameters. */
    /* Stock 2022 post-TEE path performs secure/boot parameter setup,
       including FUN_0020f968. Directly calling FUN_0020f968 left LK
       reporting a 64-bit kernel at the 32-bit boot address. */
    ldr r12, =0x002107ed
    blx r12
    ldr r7, =0x11005000
    movs r6, #64
    strb r6, [r7]
    movs r6, #80             /* UART @P: stock parameter setup returned */
    strb r6, [r7]
    movs r6, #10
    strb r6, [r7]
    ldr r12, =0x002162a1
    blx r12

    /* Apply the exact LK DRAM edits already proven by the RAM root trial. */
    ldr r0, =0x41e00000
    bl lk_root_patch
    /* UART @R only when the LK bootarg branch now contains 0xe002;
       @N identifies a skipped or ineffective LK patch. */
    ldr r5, =0x41e115dc
    ldrh r5, [r5]
    movw r6, #0xe002
    cmp r5, r6
    beq 1f
    movs r6, #78
    b 2f
1:
    movs r6, #82
2:
    ldr r7, =0x11005000
    movs r5, #64
    strb r5, [r7]
    strb r6, [r7]
    movs r5, #10
    strb r5, [r7]

    /* Stock LK and boot images are left on NAND. This stock handoff is not
       expected to return. */
    ldr r0, =0x41e00000
    ldr r1, =0x42189788
    movw r2, #0x340
    ldr r12, =0x0020e315
    blx r12
fail:
    wfi
    b fail
    .align 2
tee2_name:
    .asciz "tee2"
    .align 2
tee_load_addr:
    .word 0x43001000
tee_loaded_size:
    .word 0
    .ltorg

/* Copied from the successful, byte-guarded RAM trial. The LK image is
 * modified in DRAM after signature verification, before ATF handoff. */
.org 0x300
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

.org 0x480
.thumb_func
idme_value_redirect_template:
    movw r12, #0x39b1
    movt r12, #0x41e2
    blx r12

.org 0x500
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
