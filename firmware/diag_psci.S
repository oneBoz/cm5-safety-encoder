/*
 * firmware/diag_psci.S - bring-up diagnostic only (make DIAG=psci).
 *
 * Entry point for a PSCI CPU_ON probe. Runs with the MMU off, records the
 * entry state of the secondary core to the physical address passed as the
 * PSCI context id (x0), then powers the core off again with PSCI CPU_OFF so
 * that Circle can start it normally afterwards.
 *
 * Record layout (u64): [0] CurrentEL, [1] CPACR_EL1, [2] SCTLR_EL1,
 *                      [3] SPSel, [4] DAIF, [5] magic 0x5EAD
 */
	.text
	.globl	se_diag_psci_entry
	.balign	8
se_diag_psci_entry:
	mrs	x1, CurrentEL
	str	x1, [x0, #0]
	mrs	x1, cpacr_el1
	str	x1, [x0, #8]
	mrs	x1, sctlr_el1
	str	x1, [x0, #16]
	mrs	x1, SPSel
	str	x1, [x0, #24]
	mrs	x1, daif
	str	x1, [x0, #32]
	mov	x1, #0x5EAD
	str	x1, [x0, #40]
	dsb	sy
	ldr	x0, =0x84000002		/* PSCI CPU_OFF */
	smc	#0
1:	wfe
	b	1b
