@ The GBA dynarec's cache sync for a range (gba.c gpsp_host_cache_sync, devdocs/gba.md):
@ gpSP's own 3DS sync cleans the whole data cache and throws away the whole instruction cache
@ each time it translates code, so everything hot is fetched again; this does only the new
@ code's lines. Runs in supervisor mode through Luma3DS's svcCustomBackdoor (0x80), the
@ same call gpSP's own sync uses; the range is in gba_cs_range (start, end).

	.arm
	.text
	.balign 4

	.global gba_cs_range
	.data
	.balign 4
gba_cs_range:
	.word 0, 0

	.text
	.func gba_cache_range_kernel
gba_cache_range_kernel:
	cpsid aif
	ldr r0, =gba_cs_range
	ldr r1, [r0]
	ldr r2, [r0, #4]
	bic r1, r1, #31
	mov r3, r1
1:	mcr p15, 0, r3, c7, c10, 1      @ clean data cache line (MVA)
	add r3, r3, #32
	cmp r3, r2
	blo 1b
	mov r0, #0
	mcr p15, 0, r0, c7, c10, 4      @ data synchronization barrier
	mov r3, r1
2:	mcr p15, 0, r3, c7, c5, 1       @ invalidate instruction cache line (MVA)
	add r3, r3, #32
	cmp r3, r2
	blo 2b
	mcr p15, 0, r0, c7, c5, 6       @ flush the branch target cache
	mcr p15, 0, r0, c7, c10, 4      @ data synchronization barrier
	mcr p15, 0, r0, c7, c5, 4       @ flush the prefetch buffer
	bx lr
	.endfunc

	.global gba_cache_range
	.func gba_cache_range
gba_cache_range:
	ldr r0, =gba_cache_range_kernel
	svc 0x80                        @ svcCustomBackdoor
	bx lr
	.endfunc
	.pool
