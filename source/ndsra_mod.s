@ The achievements module for the DS's ARM7 (ra/dsmod, built into out/ra/ndsra.mod by
@ ra/dsmod/build.sh first: build_wsl.sh does), written into sd:/NDSRA.BIN by ra_prepare().
	.section .rodata
	.balign 4
	.global ndsra_mod
ndsra_mod:
	.incbin "ndsra.mod"
ndsra_mod_end:
	.balign 4
	.global ndsra_mod_size
ndsra_mod_size:
	.word ndsra_mod_end - ndsra_mod
