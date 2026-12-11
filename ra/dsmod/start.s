@ The achievements module's header and entry points (ractl.h RaModHdr). ARM code, so nds-
@ bootstrap's loader and ARM7 card engine (both ARMv4T, interworking) can call it with BX.
	.arm
	.section .init, "ax"
	.global _start
_start:
	.word	0x314D4152          @ "RAM1"
	.word	1
	.word	ra_init_entry
	.word	ra_frame_entry
	.word	__bss_start
	.word	__bss_end
	.word	__end

@ int init(RaCtl *ctl, const RaFileHdr *h, ra_read_t read, void *ud): on the loader's stack.
ra_init_entry:
	push	{r0-r3, r4, lr}
	ldr	r0, =__bss_start
	ldr	r1, =__bss_end
	mov	r2, #0
1:	cmp	r0, r1
	strlo	r2, [r0], #4
	blo	1b
	pop	{r0-r3}
	ldr	r4, =ra_init
	mov	lr, pc
	bx	r4
	pop	{r4, lr}
	bx	lr

@ void frame(void): from the card engine's VBlank handler (IRQ mode, interrupts off), on the
@ module's own stack: the game's IRQ stack is small and isn't ours (SAROO devdocs/12).
ra_frame_entry:
	push	{r4, lr}
	mov	r4, sp
	ldr	sp, =__stack_top
	ldr	r0, =ra_frame
	mov	lr, pc
	bx	r0
	mov	sp, r4
	pop	{r4, lr}
	bx	lr
	.pool

@ setjmp/longjmp for lean.c (its allocation failures): newlib's would bring in the unwinder.
	.text
	.global setjmp
	.type setjmp, %function
setjmp:
	stmia	r0, {r4-r11, sp, lr}
	mov	r0, #0
	bx	lr
	.global longjmp
	.type longjmp, %function
longjmp:
	ldmia	r0, {r4-r11, sp, lr}
	movs	r0, r1
	moveq	r0, #1
	bx	lr
