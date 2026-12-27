/* SPDX-License-Identifier: GPL-2.0-only */
/* GENERATED: do not edit. The EEPROM engine as the build assembles it: sfp_i2c_tc.c, compiled, its basic blocks laid out by place.py in
 * the order of place.order (why: place.py's head). The source to read and to change is sfp_i2c_tc.c; after a change:
 *	build_engine.sh CC OBJCOPY OUTDIR place
 * compiler: GCC: (OpenWrt GCC 15.3.0 toolchain-523654309f) 15.3.0
 * code: d3ffe154e4c1f75682fe551ded22a7dcc59091c8a5e02b81cb10b96e46fbca3c
 * 403 blocks; 68 jumps added, 27 branches inverted, 4 jumps dropped. A delay slot's instruction is set in by one space. */
	.text
	.balign	32
	.globl	engine_main
	.set	nomips16
	.set	nomicromips
	.set	noreorder

/* from here, 0xc0 in the image: the path a read takes */
/* engine_serve, block 134 */
$Lengine_serve_134:
	jal	wait_scl
	 move	$4,$0
	bne	$2,$0,$Lengine_serve_88
	 li	$2,-1
	b	$Lengine_serve_135
	 nop

	.type	wait_scl, @function
wait_scl:
	lui	$2,%hi(scl)
	addiu	$sp,$sp,-24
	lw	$13,%lo(scl)($2)
	lui	$10,%hi(t_look)
	li	$2,-1098907648
	lw	$9,%lo(t_look)($10)
	lw	$8,260($2)
	sw	$31,20($sp)
	move	$7,$4
	mfc0	$6, $9
	lui	$11,%hi(allow)
	subu	$4,$6,$9
	lw	$2,%lo(allow)($11)
	addiu	$2,$2,100
	sltu	$3,$2,$4
	beql	$3,$0,$Lwait_scl_8
	 sltu	$4,$4,51
	jal	away
	 nop
$Lwait_scl_2:
	sw	$0,%lo(allow)($11)
$Lwait_scl_3:
	li	$11,393216
	sw	$6,%lo(t_look)($10)
	addiu	$11,$11,6785
	li	$14,-1098907648
	b	$Lwait_scl_4
	 nop
/* engine_serve, block 18 */
$Lengine_serve_18:
	jal	away
	 nop
	and	$2,$11,$7
$Lengine_serve_19:
	bne	$2,$0,$Lengine_serve_20
	 sw	$6,%lo(t_look)($20)
/* engine_serve, block 24 */
$Lengine_serve_24:
	li	$2,1
	lui	$4,%hi(jt_own)
	sw	$2,28($sp)
	addiu	$4,$4,%lo(jt_own)
	sll	$2,$17,1
	addu	$4,$2,$4
	addiu	$3,$17,1
	lhu	$4,0($4)
	sb	$17,16($sp)
	and	$3,$3,$4
	sw	$3,32($sp)
	lui	$3,%hi(jt_late)
	addiu	$3,$3,%lo(jt_late)
	addu	$2,$2,$3
	sw	$17,40($sp)
	lhu	$2,0($2)
	andi	$2,$2,0x1fc
	sw	$2,36($sp)
$Lengine_serve_25:
	lw	$2,%lo(allow)($19)
	lui	$23,%hi(early)
	addiu	$2,$2,112
	addiu	$4,$sp,16
	sw	$2,%lo(allow)($19)
	jal	join_decide
	 sw	$0,%lo(early)($23)
	move	$18,$2
	lui	$2,%hi(ack_early)
	sw	$2,48($sp)
	lui	$2,%hi(jt_own)
	addiu	$2,$2,%lo(jt_own)
	sw	$2,52($sp)
	lui	$2,%hi(jt_late)
	addiu	$2,$2,%lo(jt_late)
	sw	$2,68($sp)
	b	$Lengine_serve_26
	 nop

	.type	rx_bits.constprop.0, @function
rx_bits.constprop.0:
	addiu	$sp,$sp,-56
	move	$15,$4
	move	$25,$0
	sw	$17,24($sp)
	sw	$16,20($sp)
	sw	$31,52($sp)
	sw	$23,48($sp)
	sw	$22,44($sp)
	sw	$21,40($sp)
	sw	$20,36($sp)
	sw	$19,32($sp)
	sw	$18,28($sp)
	move	$10,$0
	lui	$13,%hi(t_look)
	li	$16,-1098907648
	lui	$14,%hi(allow)
	lui	$17,%hi(scl)
$Lrx_bits_1:
	lw	$7,%lo(t_look)($13)
	lw	$11,260($16)
	mfc0	$6, $9
	lw	$2,%lo(allow)($14)
	subu	$4,$6,$7
	addiu	$2,$2,100
	sltu	$3,$2,$4
	beql	$3,$0,$Lrx_bits_20
	 sltu	$4,$4,51
	jal	away
	 li	$8,393216
$Lrx_bits_3:
	sw	$6,%lo(t_look)($13)
$Lrx_bits_4:
	sw	$0,%lo(allow)($14)
	addiu	$8,$8,6785
$Lrx_bits_5:
	lw	$23,%lo(scl)($17)
	and	$2,$23,$11
	beql	$2,$0,$Lrx_bits_23
	 subu	$2,$6,$7
	lui	$2,%hi(sda)
	lui	$19,%hi(ph_seen)
	lw	$21,%lo(sda)($2)
	lw	$2,%lo(ph_seen)($19)
	and	$11,$11,$21
	bne	$2,$0,$Lrx_bits_7
	 lui	$18,%hi(t_edge)
/* rx_bits, block 8 */
$Lrx_bits_8:
	lui	$24,%hi(hdr)
	addiu	$24,$24,%lo(hdr)
	li	$2,1
	li	$12,393216
	lw	$20,140($24)
	sw	$2,%lo(ph_seen)($19)
	sw	$6,%lo(t_edge)($18)
	move	$7,$6
	li	$22,-1098907648
	addiu	$12,$12,6785
$Lrx_bits_9:
	lw	$9,260($22)
	mfc0	$8, $9
	subu	$4,$8,$7
	sltu	$2,$4,101
	bnel	$2,$0,$Lrx_bits_11
	 and	$2,$23,$9
	b	$Lrx_bits_10
	 nop
/* rx_bits, block 12 */
$Lrx_bits_12:
	and	$9,$21,$9
	beq	$11,$9,$Lrx_bits_38
	 move	$7,$8
	lw	$9,260($22)
	mfc0	$7, $9
	subu	$4,$7,$8
	sltu	$2,$4,101
	bnel	$2,$0,$Lrx_bits_15
	 and	$2,$23,$9
	b	$Lrx_bits_14
	 nop
/* engine_step, block 5 */
$Lengine_step_5:
	li	$3,2
	sw	$3,24($2)
	sync
	lw	$31,20($sp)
	j	engine_serve
	 addiu	$sp,$sp,24

	.type	engine_serve, @function
engine_serve:
	addiu	$sp,$sp,-112
	sw	$31,108($sp)
	sw	$fp,104($sp)
	sw	$23,100($sp)
	sw	$22,96($sp)
	sw	$21,92($sp)
	sw	$20,88($sp)
	sw	$19,84($sp)
	sw	$18,80($sp)
	sw	$17,76($sp)
	sw	$16,72($sp)
	mfc0	$2, $9
	lui	$16,%hi(hdr)
	addiu	$16,$16,%lo(hdr)
	sw	$2,60($sp)
	lw	$2,32($16)
	addiu	$2,$2,1
	sw	$2,32($16)
	li	$2,-1098907648
	lw	$2,260($2)
	mfc0	$3, $9
	lui	$20,%hi(t_look)
	lui	$19,%hi(allow)
	sw	$3,%lo(t_look)($20)
	beq	$4,$0,$Lengine_serve_4
	 sw	$0,%lo(allow)($19)
	lui	$3,%hi(sda)
	lw	$4,%lo(sda)($3)
	and	$3,$4,$2
	bnel	$3,$0,$Lengine_serve_3
	 li	$3,-1098907648
	lui	$3,%hi(scl)
	lw	$3,%lo(scl)($3)
	and	$3,$2,$3
	beq	$3,$0,$Lengine_serve_3
	 li	$3,-1098907648
/* engine_serve, block 4 */
$Lengine_serve_4:
	bnel	$5,$0,$Lengine_serve_13
	 li	$2,-1625292800
	lui	$3,%hi(sda)
	lw	$3,%lo(sda)($3)
	and	$3,$2,$3
	bnel	$3,$0,$Lengine_serve_8
	 lw	$4,84($16)
	lui	$4,%hi(scl)
	lw	$4,%lo(scl)($4)
	and	$4,$2,$4
	bnel	$4,$0,$Lengine_serve_13
	 li	$2,-1625292800
	b	$Lengine_serve_7
	 nop

	.type	ack, @function
ack:
	addiu	$sp,$sp,-24
	sw	$31,20($sp)
	jal	look1
	 lui	$10,%hi(scl)
	jal	clock_gone
	 move	$6,$2
	move	$15,$2
	lui	$2,%hi(early)
	li	$3,1
	lw	$4,%lo(early)($2)
	sw	$0,%lo(early)($2)
	lw	$2,%lo(scl)($10)
	beq	$4,$3,$Lack_1
	 and	$2,$6,$2
/* ack, block 6 */
	or	$15,$15,$2
	bne	$15,$0,$Lack_4
	 lui	$3,%hi(sda)
	li	$2,-1098907648
	lw	$4,%lo(sda)($3)
	sw	$4,324($2)
	lw	$3,%lo(sda)($3)
	sw	$3,328($2)
	jal	look1
	 nop
	lw	$15,%lo(scl)($10)
	move	$6,$2
	and	$15,$2,$15
	sltu	$15,$0,$15
	lw	$2,%lo(scl)($10)
$Lack_8:
	and	$6,$6,$2
	bne	$6,$0,$Lack_11
	 nop
	jal	wait_scl
	 li	$4,1
	bne	$2,$0,$Lack_10
	 nop
/* ack, block 11 */
$Lack_11:
	jal	wait_scl
	 move	$4,$0
	jal	sda_rel
	 move	$4,$2
	bnel	$4,$0,$Lack_13
	 li	$15,-1
	bnel	$15,$0,$Lack_5
	 lui	$2,%hi(hdr)
$Lack_13:
	lw	$31,20($sp)
	move	$2,$15
	jr	$31
	 addiu	$sp,$sp,24
/* engine_main, block 11 */
$Lengine_main_11:
	bnel	$7,$13,$Lengine_main_8
	 addiu	$5,$5,1
	b	$Lengine_main_12
	 nop

	.type	wait_stop, @function
wait_stop:
	addiu	$sp,$sp,-24
	sw	$31,20($sp)
	mfc0	$10, $9
	jal	look1
	 lui	$12,%hi(scl)
	li	$8,393216
	move	$6,$2
	lui	$9,%hi(t_look)
	lui	$13,%hi(sda)
	addiu	$8,$8,6785
	li	$2,-1098907648
$Lwait_stop_1:
	move	$7,$6
	lw	$6,260($2)
	mfc0	$11, $9
	lw	$4,%lo(t_look)($9)
	subu	$4,$11,$4
	sltu	$2,$4,101
	bne	$2,$0,$Lwait_stop_3
	 lw	$3,%lo(scl)($12)
	b	$Lwait_stop_2
	 nop
/* look1, block 2 */
$Llook1_2:
	bnel	$4,$0,$Llook1_5
	 sw	$6,%lo(t_look)($8)
	lui	$4,%hi(hdr)
	addiu	$4,$4,%lo(hdr)
	addu	$3,$3,$5
	lw	$5,148($4)
	subu	$3,$3,$6
	sltu	$5,$3,$5
	bnel	$5,$0,$Llook1_4
	 sw	$3,148($4)
	b	$Llook1_4
	 nop

	.type	bank_sync, @function
bank_sync:
	li	$3,976
	mul	$5,$4,$3
	li	$2,-1625292800
	addu	$2,$5,$2
	lbu	$3,1474($2)
	lui	$2,%hi(req)
	addiu	$2,$2,%lo(req)
	addu	$2,$4,$2
	lbu	$5,0($2)
	bne	$5,$3,$Lbank_sync_1
	 nop
/* bank_sync, block 2 */
$Lbank_sync_2:
	jr	$31
	 nop
/* rx_bits, block 52 */
$Lrx_bits_52:
	lw	$2,%lo(allow)($14)
	addiu	$2,$2,66
	jal	look1
	 sw	$2,%lo(allow)($14)
	jal	clock_gone
	 move	$6,$2
	bnel	$2,$0,$Lrx_bits_54
	 li	$12,3
	lw	$2,%lo(scl)($17)
	and	$6,$6,$2
	li	$2,2
	movn	$12,$2,$6
$Lrx_bits_54:
	lui	$2,%hi(early)
	sw	$12,%lo(early)($2)
	b	$Lrx_bits_55
	 nop
/* engine_serve, block 135 */
$Lengine_serve_135:
	addiu	$23,$23,-1
	bne	$23,$2,$Lengine_serve_85
	 sra	$15,$fp,$23
	jal	sda_rel
	 li	$4,1
	lw	$2,48($16)
	addiu	$2,$2,1
	sw	$2,48($16)
	lw	$2,%lo(allow)($19)
	addiu	$2,$2,82
	jal	wait_scl
	 sw	$2,%lo(allow)($19)
	beq	$2,$0,$Lengine_serve_137
	 lui	$3,%hi(sda)
/* engine_serve, block 122 */
$Lengine_serve_122:
	li	$2,-1098907648
	lw	$4,%lo(sda)($3)
	sw	$4,288($2)
	lw	$4,%lo(sda)($3)
	sw	$4,304($2)
	lw	$2,260($2)
	lw	$3,%lo(sda)($3)
	and	$3,$2,$3
	bne	$3,$0,$Lengine_serve_11
	 lw	$3,%lo(scl)($22)
	b	$Lengine_serve_123
	 nop
/* engine_main, block 3 */
$Lengine_main_3:
	lbu	$24,0($24)
	beql	$24,$15,$Lengine_main_6
	 sll	$24,$14,$5
	b	$Lengine_main_4
	 nop
/* ours_at, block 5 */
$Lours_at_5:
	li	$2,1
$Lours_at_6:
	jr	$31
	 nop
/* rx_bits, block 20 */
$Lrx_bits_20:
	bne	$4,$0,$Lrx_bits_3
	 li	$8,393216
	lui	$3,%hi(hdr)
	addiu	$3,$3,%lo(hdr)
	addu	$2,$7,$2
	lw	$4,148($3)
	subu	$2,$2,$6
	sltu	$4,$2,$4
	bnel	$4,$0,$Lrx_bits_3
	 sw	$2,148($3)
	b	$Lrx_bits_4
	 sw	$6,%lo(t_look)($13)

	.type	lost, @function
lost:
	lui	$2,%hi(ph)
	lw	$5,%lo(ph)($2)
	addiu	$2,$2,%lo(ph)
	lw	$3,4($2)
	addiu	$2,$5,-1
	addiu	$6,$3,-1
	sltu	$2,$2,$6
	bnel	$2,$0,$Llost_2
	 move	$3,$5
	beq	$3,$0,$Llost_3
	 li	$2,1
$Llost_2:
	addiu	$4,$4,100
	sltu	$4,$4,$3
	xori	$2,$4,0x1
$Llost_3:
	jr	$31
	 nop
/* engine_serve, block 146 */
$Lengine_serve_146:
	bnel	$24,$2,$Lengine_serve_148
	 li	$2,-6
	b	$Lengine_serve_147
	 nop
/* engine_serve, block 148 */
$Lengine_serve_148:
	bnel	$24,$2,$Lengine_serve_150
	 lw	$2,%lo(allow)($19)
	b	$Lengine_serve_149
	 nop
/* engine_serve, block 11 */
$Lengine_serve_11:
	jal	bank_sync
	 move	$4,$0
	jal	bank_sync
	 li	$4,1
	mfc0	$2, $9
	lw	$3,60($sp)
	subu	$2,$2,$3
	lw	$3,68($16)
	addu	$3,$3,$2
	sw	$3,68($16)
	lw	$3,72($16)
	sltu	$3,$3,$2
	bnel	$3,$0,$Lengine_serve_12
	 sw	$2,72($16)
$Lengine_serve_12:
	lw	$2,28($16)
	lw	$31,108($sp)
	addiu	$2,$2,1
	lw	$fp,104($sp)
	lw	$23,100($sp)
	lw	$22,96($sp)
	lw	$21,92($sp)
	lw	$20,88($sp)
	lw	$19,84($sp)
	lw	$18,80($sp)
	lw	$17,76($sp)
	sw	$2,28($16)
	lw	$16,72($sp)
	jr	$31
	 addiu	$sp,$sp,112
/* wait_scl, block 8 */
$Lwait_scl_8:
	bnel	$4,$0,$Lwait_scl_3
	 sw	$0,%lo(allow)($11)
	lui	$3,%hi(hdr)
	addiu	$3,$3,%lo(hdr)
	addu	$2,$9,$2
	lw	$4,148($3)
	subu	$2,$2,$6
	sltu	$4,$2,$4
	bnel	$4,$0,$Lwait_scl_2
	 sw	$2,148($3)
	b	$Lwait_scl_3
	 sw	$0,%lo(allow)($11)
/* engine_serve, block 28 */
$Lengine_serve_28:
	addiu	$2,$2,16
	sw	$2,%lo(allow)($19)
	lw	$2,36($sp)
	bne	$2,$0,$Lengine_serve_32
	 li	$2,8
	subu	$2,$2,$3
	li	$6,1
	lw	$3,32($sp)
	sll	$2,$6,$2
	bne	$3,$2,$Lengine_serve_32
	 move	$5,$0
	lw	$4,40($sp)
	jal	ours_at
	 andi	$4,$4,0x7f
	beq	$2,$0,$Lengine_serve_32
	 lw	$2,48($sp)
	sw	$6,%lo(ack_early)($2)
	lui	$2,%hi(sda)
	lw	$3,%lo(sda)($2)
	li	$2,-1098907648
	sw	$3,324($2)
	b	$Lengine_serve_32
	 nop
/* engine_serve, block 126 */
$Lengine_serve_126:
	li	$2,-1098907648
	sw	$3,324($2)
	lw	$3,%lo(sda)($18)
	sw	$3,328($2)
	b	$Lengine_serve_87
	 lw	$2,%lo(allow)($19)
/* engine_serve, block 83 */
$Lengine_serve_83:
	lbu	$fp,1($4)
$Lengine_serve_84:
	srl	$4,$3,3
	addu	$4,$17,$4
	andi	$5,$3,0x7
	li	$2,1
	sll	$2,$2,$5
	lbu	$5,929($4)
	li	$23,7
	or	$2,$2,$5
	sb	$2,929($4)
	addiu	$2,$3,1
	sb	$2,0($17)
	lw	$2,%lo(allow)($19)
	addiu	$2,$2,22
	sw	$2,%lo(allow)($19)
	sra	$15,$fp,$23
	b	$Lengine_serve_85
	 nop
/* sample_sda, block 6 */
$Lsample_sda_6:
	lw	$2,%lo(sda)($13)
	and	$2,$10,$2
	beql	$2,$0,$Lsample_sda_14
	 lw	$2,0($6)
	lw	$2,0($7)
	addiu	$2,$2,1
	sw	$2,0($7)
$Lsample_sda_8:
	addiu	$8,$8,1
	beq	$8,$14,$Lsample_sda_15
	 lw	$31,20($sp)
	lw	$10,260($15)
	mfc0	$11, $9
	lw	$4,%lo(t_look)($9)
	subu	$4,$11,$4
	sltu	$2,$4,101
	bnel	$2,$0,$Lsample_sda_5
	 sw	$11,%lo(t_look)($9)
	b	$Lsample_sda_10
	 nop
/* wait_stop, block 2 */
$Lwait_stop_2:
	jal	away
	 nop
	lw	$3,%lo(scl)($12)
$Lwait_stop_3:
	and	$2,$3,$6
	bne	$2,$0,$Lwait_stop_4
	 sw	$11,%lo(t_look)($9)
/* wait_stop, block 7 */
$Lwait_stop_7:
	xor	$7,$7,$6
$Lwait_stop_8:
	and	$7,$7,$3
	beq	$7,$0,$Lwait_stop_10
	 nop
	mfc0	$10, $9
	b	$Lwait_stop_10
	 nop

	.type	join_decide, @function
join_decide:
	lw	$7,16($4)
	beq	$7,$0,$Ljoin_decide_10
	 nop
	lw	$3,12($4)
	sltu	$2,$3,10
	beq	$2,$0,$Ljoin_decide_11
	 li	$6,9
	subu	$5,$6,$3
	li	$2,1
	sll	$2,$2,$5
	and	$2,$2,$7
	bne	$2,$0,$Ljoin_decide_5
	 nop
	beq	$3,$6,$Ljoin_decide_11
	 nop
	jr	$31
	 li	$2,-1
/* rx_bits, block 38 */
$Lrx_bits_38:
	subu	$2,$7,$6
$Lrx_bits_39:
	sltu	$2,$2,$12
	bne	$2,$0,$Lrx_bits_9
	 lw	$20,140($24)
	b	$Lrx_bits_40
	 nop
/* engine_serve, block 26 */
$Lengine_serve_26:
	li	$2,-1
	bne	$18,$2,$Lengine_serve_46
	 lw	$3,28($sp)
	sltu	$2,$3,7
	beq	$2,$0,$Lengine_serve_28
	 lw	$2,%lo(allow)($19)
/* engine_serve, block 32 */
$Lengine_serve_32:
	jal	rx_bits.constprop.0
	 li	$4,1
	move	$18,$2
	lw	$2,48($sp)
	sw	$0,%lo(ack_early)($2)
	lw	$2,%lo(early)($23)
	slt	$4,$2,2
	beq	$4,$0,$Lengine_serve_33
	 li	$3,2
/* engine_serve, block 44 */
	beql	$2,$0,$Lengine_serve_53
	 li	$2,-2
	lw	$2,%lo(allow)($19)
	addiu	$2,$2,147
	sw	$2,%lo(allow)($19)
	lw	$2,28($sp)
	addiu	$2,$2,1
	sw	$2,28($sp)
	lw	$2,40($sp)
	sll	$2,$2,1
	andi	$2,$2,0xff
	or	$18,$18,$2
$Lengine_serve_46:
	bltz	$18,$Lengine_serve_47
	 lw	$4,28($sp)
/* engine_serve, block 62 */
	lui	$fp,%hi(addr_whole)
	xori	$2,$4,0x9
	sltu	$2,$2,1
	sw	$2,%lo(addr_whole)($fp)
	li	$2,9
	beql	$4,$2,$Lengine_serve_66
	 lw	$2,36($16)
	b	$Lengine_serve_63
	 nop
/* wait_stop, block 4 */
$Lwait_stop_4:
	and	$2,$3,$7
	beql	$2,$0,$Lwait_stop_8
	 xor	$7,$7,$6
	lw	$2,%lo(sda)($13)
	and	$4,$2,$7
	bnel	$4,$0,$Lwait_stop_8
	 xor	$7,$7,$6
	and	$2,$2,$6
	beq	$2,$0,$Lwait_stop_7
	 lw	$31,20($sp)
/* wait_stop, block 12 */
$Lwait_stop_12:
	jr	$31
	 addiu	$sp,$sp,24
/* engine_main, block 8 */
$Lengine_main_8:
	bne	$5,$13,$Lengine_main_2
	 addiu	$7,$7,1
	b	$Lengine_main_9
	 nop
/* sample_sda, block 11 */
$Lsample_sda_11:
	bnel	$4,$0,$Lsample_sda_3
	 sw	$8,%lo(t_look)($9)
	addu	$2,$2,$3
	lui	$3,%hi(hdr)
	addiu	$3,$3,%lo(hdr)
	subu	$2,$2,$8
	lw	$4,148($3)
	sltu	$4,$2,$4
	bnel	$4,$0,$Lsample_sda_2
	 sw	$2,148($3)
	b	$Lsample_sda_13
	 nop
/* join_decide, block 10 */
$Ljoin_decide_10:
	jr	$31
	 li	$2,-4
/* engine_main, block 23 */
$Lengine_main_23:
	jal	engine_step
	 nop
	b	$Lengine_main_23
	 nop
/* engine_serve, block 128 */
$Lengine_serve_128:
	jal	sample_sda
	 addiu	$4,$sp,44
	move	$11,$2
	lw	$2,16($sp)
	bne	$2,$0,$Lengine_serve_134
	 lw	$2,44($sp)
	b	$Lengine_serve_129
	 nop
/* wait_stop, block 10 */
$Lwait_stop_10:
	mfc0	$2, $9
	subu	$2,$2,$10
	sltu	$2,$2,$8
	bnel	$2,$0,$Lwait_stop_1
	 li	$2,-1098907648
	b	$Lwait_stop_11
	 nop
/* engine_serve, block 120 */
$Lengine_serve_120:
	bltz	$18,$Lengine_serve_121
	 lbu	$7,%lo(eff)($21)
/* engine_serve, block 67 */
$Lengine_serve_67:
	sra	$24,$18,1
	bne	$24,$7,$Lengine_serve_68
	 move	$25,$0
/* engine_serve, block 70 */
$Lengine_serve_70:
	lw	$4,%lo(early)($23)
	li	$2,1
	bne	$4,$2,$Lengine_serve_111
	 nop
	lw	$2,40($16)
$Lengine_serve_72:
	addiu	$2,$2,1
	jal	ack
	 sw	$2,40($16)
	bne	$2,$0,$Lengine_serve_121
	 subu	$2,$0,$25
	li	$17,-1625292800
	lw	$4,%lo(allow)($19)
	andi	$2,$2,0x3d0
	addiu	$17,$17,512
	addu	$17,$2,$17
	addiu	$2,$2,-976
	addiu	$4,$4,120
	sltu	$2,$2,1
	andi	$18,$18,0x1
	sw	$4,%lo(allow)($19)
	beq	$18,$0,$Lengine_serve_116
	 sw	$2,52($sp)
	li	$2,393216
	addiu	$2,$2,6785
	lui	$18,%hi(sda)
	sw	$2,48($sp)
	lbu	$3,0($17)
$Lengine_serve_75:
	seb	$2,$3
	bgez	$2,$Lengine_serve_82
	 move	$4,$3
	lw	$5,52($sp)
	addiu	$2,$21,%lo(eff)
	addu	$2,$5,$2
	li	$5,81
	lbu	$2,0($2)
	andi	$2,$2,0x7f
	bnel	$2,$5,$Lengine_serve_83
	 addu	$4,$17,$4
	b	$Lengine_serve_77
	 nop

	.type	addr_lost, @function
addr_lost:
	lui	$2,%hi(away_max)
	lw	$4,%lo(away_max)($2)
	beq	$4,$0,$Laddr_lost_2
	 nop
	j	lost
	 nop
/* engine_serve, block 111 */
$Lengine_serve_111:
	jal	addr_lost
	 nop
	beql	$2,$0,$Lengine_serve_72
	 lw	$2,40($16)
	xori	$5,$18,0xa2
	sltu	$5,$0,$5
	jal	ours_at
	 xori	$4,$24,0x1
	beq	$2,$0,$Lengine_serve_36
	 lw	$2,%lo(addr_whole)($fp)
	bnel	$2,$0,$Lengine_serve_72
	 lw	$2,40($16)
	b	$Lengine_serve_114
	 nop
/* join_decide, block 5 */
$Ljoin_decide_5:
	bne	$7,$2,$Ljoin_decide_11
	 nop
	lw	$2,20($4)
	bne	$2,$0,$Ljoin_decide_11
	 nop
	bne	$3,$6,$Ljoin_decide_9
	 lw	$4,24($4)
	b	$Ljoin_decide_8
	 nop
/* engine_main, block 2 */
$Lengine_main_2:
	sltu	$24,$7,9
	beq	$24,$0,$Lengine_main_11
	 addu	$24,$11,$7
	b	$Lengine_main_3
	 nop

	.type	engine_step, @function
engine_step:
	addiu	$sp,$sp,-24
	sw	$31,20($sp)
	jal	bank_sync
	 move	$4,$0
	jal	bank_sync
	 li	$4,1
	lui	$2,%hi(hdr)
	addiu	$2,$2,%lo(hdr)
	li	$3,1
	sw	$3,24($2)
	sync
	li	$3,-1098907648
	lui	$4,%hi(sda)
	lw	$5,288($3)
	lw	$6,%lo(sda)($4)
	and	$5,$6,$5
	bnel	$5,$0,$Lengine_step_1
	 sw	$6,288($3)
$Lengine_step_1:
	lw	$6,%lo(sda)($4)
	li	$3,-1098907648
	sw	$6,304($3)
	sync
	lw	$3,260($3)
	bnel	$5,$0,$Lengine_step_5
	 move	$4,$0
	lw	$4,%lo(sda)($4)
	and	$4,$3,$4
	beq	$4,$0,$Lengine_step_3
	 lui	$4,%hi(scl)
/* engine_step, block 4 */
$Lengine_step_4:
	wait
	li	$4,1
	b	$Lengine_step_5
	 nop
/* engine_serve, block 49 */
$Lengine_serve_49:
	addiu	$2,$18,5
	b	$Lengine_serve_50
	 nop
/* engine_serve, block 137 */
$Lengine_serve_137:
	jal	look1
	 lw	$10,%lo(sda)($18)
	and	$2,$2,$10
	bne	$2,$0,$Lengine_serve_101
	 nop
	jal	wait_scl
	 move	$4,$0
	beql	$2,$0,$Lengine_serve_75
	 lbu	$3,0($17)
	b	$Lengine_serve_139
	 nop
/* engine_serve, block 8 */
$Lengine_serve_8:
	addiu	$4,$4,1
	beq	$3,$0,$Lengine_serve_10
	 sw	$4,84($16)
	lui	$3,%hi(scl)
	lw	$3,%lo(scl)($3)
	and	$2,$2,$3
	bne	$2,$0,$Lengine_serve_11
	 nop
	b	$Lengine_serve_10
	 nop
/* rx_bits, block 48 */
$Lrx_bits_48:
	lw	$5,%lo(away_last)($2)
$Lrx_bits_49:
	lui	$2,%hi(away_bit)
	lw	$3,%lo(ph_seen)($19)
	sw	$5,%lo(away_bit)($2)
	beq	$3,$0,$Lrx_bits_51
	 lw	$2,%lo(t_look)($13)
	lui	$3,%hi(ph)
	addiu	$3,$3,%lo(ph)
	lw	$4,%lo(t_edge)($18)
	lw	$7,4($3)
	subu	$4,$2,$4
	addiu	$6,$4,-1
	addiu	$7,$7,-1
	sltu	$6,$6,$7
	bnel	$6,$0,$Lrx_bits_51
	 sw	$4,4($3)
$Lrx_bits_51:
	li	$3,1
	sw	$3,%lo(ph_seen)($19)
	lui	$3,%hi(t_fall0)
	sw	$2,%lo(t_edge)($18)
	subu	$2,$2,$5
	bne	$12,$0,$Lrx_bits_52
	 sw	$2,%lo(t_fall0)($3)
/* rx_bits, block 55 */
$Lrx_bits_55:
	sll	$10,$10,1
	sltu	$11,$0,$11
	addiu	$25,$25,1
	bne	$25,$15,$Lrx_bits_1
	 or	$10,$11,$10
	lw	$31,52($sp)
/* rx_bits, block 34 */
$Lrx_bits_34:
	lw	$23,48($sp)
	lw	$22,44($sp)
	lw	$21,40($sp)
	lw	$20,36($sp)
	lw	$19,32($sp)
	lw	$18,28($sp)
	lw	$17,24($sp)
	lw	$16,20($sp)
	move	$2,$10
	jr	$31
	 addiu	$sp,$sp,56

	.type	sda_rel, @function
sda_rel:
	lui	$2,%hi(sda)
	lw	$3,%lo(sda)($2)
	li	$2,-1098907648
	sw	$3,332($2)
	jr	$31
	 nop
/* addr_lost, block 2 */
$Laddr_lost_2:
	jr	$31
	 move	$2,$0
/* engine_serve, block 53 */
$Lengine_serve_53:
	beq	$18,$2,$Lengine_serve_54
	 lui	$2,%hi(sr_whole)
/* engine_serve, block 56 */
	bltz	$18,$Lengine_serve_49
	 lw	$2,%lo(allow)($19)
	sltu	$3,$0,$18
	addiu	$2,$2,231
	sw	$2,%lo(allow)($19)
	lw	$2,28($sp)
	addiu	$4,$2,1
	sw	$4,28($sp)
	addiu	$4,$sp,16
	addu	$4,$4,$2
	sb	$3,0($4)
	lw	$4,40($sp)
	sll	$4,$4,1
	or	$4,$4,$3
	sw	$4,40($sp)
	sltu	$4,$2,10
	beql	$4,$0,$Lengine_serve_60
	 sw	$0,36($sp)
	sll	$2,$2,1
	addu	$2,$2,$3
	lw	$3,52($sp)
	sll	$2,$2,1
	addu	$3,$2,$3
	lhu	$4,0($3)
	lw	$3,32($sp)
	and	$3,$3,$4
	sw	$3,32($sp)
	lw	$3,68($sp)
	addu	$2,$2,$3
	lhu	$3,0($2)
	lw	$2,36($sp)
	and	$2,$2,$3
	sw	$2,36($sp)
$Lengine_serve_59:
	jal	join_decide
	 addiu	$4,$sp,16
	b	$Lengine_serve_26
	 move	$18,$2
/* rx_bits, block 7 */
$Lrx_bits_7:
	lui	$5,%hi(ph)
	lw	$2,%lo(t_edge)($18)
	lw	$4,%lo(ph)($5)
	subu	$2,$6,$2
	addiu	$3,$2,-1
	addiu	$4,$4,-1
	sltu	$3,$3,$4
	bnel	$3,$0,$Lrx_bits_8
	 sw	$2,%lo(ph)($5)
	b	$Lrx_bits_8
	 nop
/* rx_bits, block 23 */
$Lrx_bits_23:
	sltu	$2,$2,$8
	beq	$2,$0,$Lrx_bits_24
	 lui	$2,%hi(hdr+56)
/* rx_bits, block 26 */
	lw	$11,260($16)
	mfc0	$9, $9
	subu	$4,$9,$6
	sltu	$2,$4,101
	bnel	$2,$0,$Lrx_bits_28
	 sw	$9,%lo(t_look)($13)
	jal	away
	 nop
	sw	$9,%lo(t_look)($13)
$Lrx_bits_28:
	b	$Lrx_bits_5
	 move	$6,$9

	.type	look1, @function
look1:
	li	$2,-1098907648
	lw	$9,260($2)
	mfc0	$6, $9
	lui	$8,%hi(t_look)
	lui	$7,%hi(allow)
	lw	$3,%lo(t_look)($8)
	lw	$5,%lo(allow)($7)
	subu	$4,$6,$3
	addiu	$5,$5,100
	sltu	$2,$5,$4
	beql	$2,$0,$Llook1_2
	 sltu	$4,$4,51
	addiu	$sp,$sp,-24
	sw	$31,20($sp)
	jal	away
	 nop
	lw	$31,20($sp)
	move	$2,$9
	sw	$6,%lo(t_look)($8)
	sw	$0,%lo(allow)($7)
	jr	$31
	 addiu	$sp,$sp,24

	.type	clock_gone, @function
clock_gone:
	lui	$2,%hi(away_bit)
	lw	$2,%lo(away_bit)($2)
	beq	$2,$0,$Lclock_gone_4
	 nop
	lui	$2,%hi(ph)
	lw	$3,%lo(ph)($2)
	beql	$3,$0,$Lclock_gone_4
	 li	$2,1
	addiu	$2,$2,%lo(ph)
	lw	$4,4($2)
	beql	$4,$0,$Lclock_gone_4
	 li	$2,1
	lui	$2,%hi(t_look)
	lui	$5,%hi(t_fall0)
	lw	$2,%lo(t_look)($2)
	lw	$5,%lo(t_fall0)($5)
	addiu	$2,$2,100
	subu	$2,$2,$5
	addu	$3,$3,$4
	sltu	$2,$2,$3
	xori	$2,$2,0x1
$Lclock_gone_4:
	jr	$31
	 nop
/* rx_bits, block 17 */
$Lrx_bits_17:
	lw	$2,140($24)
$Lrx_bits_18:
	bnel	$20,$2,$Lrx_bits_48
	 lui	$2,%hi(away_last)
	b	$Lrx_bits_49
	 move	$5,$0
/* engine_serve, block 116 */
$Lengine_serve_116:
	lw	$2,52($sp)
	lw	$3,56($sp)
	addu	$2,$2,$3
	sw	$2,52($sp)
$Lengine_serve_117:
	jal	rx_bits.constprop.0
	 li	$4,8
	move	$24,$2
	li	$2,-2
	bnel	$24,$2,$Lengine_serve_146
	 li	$2,-3
	jal	wait_scl
	 move	$4,$0
	bne	$2,$0,$Lengine_serve_121
	 lw	$2,%lo(allow)($19)
	li	$4,8
	addiu	$2,$2,81
	sw	$2,%lo(allow)($19)
	lw	$2,64($sp)
	jal	rx_bits.constprop.0
	 sw	$0,%lo(away_max)($2)
	move	$18,$2
	li	$2,1
	sw	$2,%lo(addr_whole)($fp)
	lw	$2,%lo(allow)($19)
	addiu	$2,$2,126
	sw	$2,%lo(allow)($19)
	li	$2,-6
	beq	$18,$2,$Lengine_serve_101
	 nop
	b	$Lengine_serve_120
	 nop
/* engine_serve, block 3 */
$Lengine_serve_3:
	lw	$5,288($3)
	and	$5,$4,$5
	b	$Lengine_serve_4
	 nop
/* rx_bits, block 15 */
$Lrx_bits_15:
	beq	$2,$0,$Lrx_bits_16
	 sw	$7,%lo(t_look)($13)
/* rx_bits, block 29 */
	and	$9,$21,$9
	beq	$11,$9,$Lrx_bits_39
	 subu	$2,$7,$6
	lw	$2,140($24)
	bne	$2,$20,$Lrx_bits_31
	 nop
/* rx_bits, block 57 */
	beq	$9,$0,$Lrx_bits_32
	 move	$2,$0
	b	$Lrx_bits_58
	 nop

	.type	ours_at, @function
ours_at:
	lui	$3,%hi(eff)
	move	$2,$5
	lbu	$5,%lo(eff)($3)
	beq	$5,$4,$Lours_at_5
	 addiu	$3,$3,%lo(eff)
	lbu	$3,1($3)
	beql	$3,$4,$Lours_at_6
	 li	$2,1
	b	$Lours_at_2
	 nop
/* engine_serve, block 20 */
$Lengine_serve_20:
	and	$7,$12,$7
	sltu	$7,$0,$7
	beq	$7,$17,$Lengine_serve_41
	 nop
	b	$Lengine_serve_21
	 nop
/* engine_serve, block 47 */
$Lengine_serve_47:
	beql	$fp,$0,$Lengine_serve_61
	 lw	$2,64($16)
	lw	$2,44($16)
	addiu	$2,$2,1
	sw	$2,44($16)
	b	$Lengine_serve_49
	 nop
/* wait_scl, block 15 */
$Lwait_scl_15:
	jal	away
	 nop
	sw	$12,%lo(t_look)($10)
$Lwait_scl_16:
	move	$6,$12
/* wait_scl, block 4 */
$Lwait_scl_4:
	and	$8,$8,$13
	sltu	$8,$0,$8
	beq	$8,$7,$Lwait_scl_5
	 subu	$2,$6,$9
/* wait_scl, block 11 */
	sltu	$2,$2,$11
	bne	$2,$0,$Lwait_scl_14
	 lui	$2,%hi(hdr)
	b	$Lwait_scl_12
	 nop
/* engine_serve, block 82 */
$Lengine_serve_82:
	addu	$4,$17,$4
	b	$Lengine_serve_83
	 nop
/* wait_scl, block 5 */
$Lwait_scl_5:
	lui	$8,%hi(ph_seen)
	lw	$2,%lo(ph_seen)($8)
	beq	$2,$0,$Lwait_scl_7
	 lui	$5,%hi(t_edge)
	xori	$7,$7,0x1
	lui	$4,%hi(ph)
	addiu	$4,$4,%lo(ph)
	sll	$7,$7,2
	addu	$7,$7,$4
	lw	$2,%lo(t_edge)($5)
	lw	$4,0($7)
	subu	$2,$6,$2
	addiu	$3,$2,-1
	addiu	$4,$4,-1
	sltu	$3,$3,$4
	bnel	$3,$0,$Lwait_scl_7
	 sw	$2,0($7)
$Lwait_scl_7:
	li	$2,1
	sw	$2,%lo(ph_seen)($8)
	sw	$6,%lo(t_edge)($5)
	move	$2,$0
/* wait_scl, block 13 */
$Lwait_scl_13:
	lw	$31,20($sp)
	jr	$31
	 addiu	$sp,$sp,24
/* engine_main, block 21 */
$Lengine_main_21:
	addu	$7,$5,$3
	sb	$0,1($7)
	addu	$7,$4,$3
	addiu	$3,$3,1
	bne	$3,$6,$Lengine_main_21
	 sb	$0,1($7)
	b	$Lengine_main_22
	 nop
/* engine_serve, block 13 */
$Lengine_serve_13:
	lw	$2,2472($2)
	beq	$2,$0,$Lengine_serve_11
	 lui	$21,%hi(eff)
	addiu	$2,$21,%lo(eff)
	sw	$2,56($sp)
$Lengine_serve_15:
	mfc0	$10, $9
	lui	$2,%hi(away_max)
	sw	$2,64($sp)
	sw	$0,%lo(away_max)($2)
	lui	$2,%hi(ph_seen)
	lui	$22,%hi(scl)
	sw	$0,%lo(ph_seen)($2)
	lui	$2,%hi(ph)
	addiu	$3,$2,%lo(ph)
	sw	$0,%lo(ph)($2)
	jal	look1
	 sw	$0,4($3)
	lw	$11,%lo(scl)($22)
	and	$3,$2,$11
	beql	$3,$0,$Lengine_serve_43
	 li	$2,508
	lui	$3,%hi(sda)
	li	$8,-1098907648
	lw	$12,%lo(sda)($3)
	li	$9,6000
	and	$fp,$2,$12
	li	$2,393216
	addiu	$2,$2,6784
	sltu	$17,$0,$fp
	sw	$2,48($sp)
	sltu	$fp,$fp,1
$Lengine_serve_17:
	lw	$7,260($8)
	mfc0	$6, $9
	lw	$4,%lo(t_look)($20)
	subu	$4,$6,$4
	sltu	$2,$4,101
	bnel	$2,$0,$Lengine_serve_19
	 and	$2,$11,$7
	b	$Lengine_serve_18
	 nop
/* rx_bits, block 32 */
$Lrx_bits_32:
	lui	$3,%hi(sr_whole)
	xori	$2,$2,0x1
	sw	$2,%lo(sr_whole)($3)
	li	$10,-2
$Lrx_bits_33:
	lw	$31,52($sp)
	b	$Lrx_bits_34
	 nop
/* wait_scl, block 14 */
$Lwait_scl_14:
	lw	$8,260($14)
	mfc0	$12, $9
	subu	$4,$12,$6
	sltu	$2,$4,101
	bnel	$2,$0,$Lwait_scl_16
	 sw	$12,%lo(t_look)($10)
	b	$Lwait_scl_15
	 nop
/* sample_sda, block 13 */
$Lsample_sda_13:
	b	$Lsample_sda_3
	 sw	$8,%lo(t_look)($9)

	.type	sample_sda, @function
sample_sda:
	addiu	$sp,$sp,-24
	lui	$9,%hi(t_look)
	li	$2,-1098907648
	sw	$31,20($sp)
	sw	$0,0($5)
	sw	$0,0($4)
	lw	$3,%lo(t_look)($9)
	lw	$10,260($2)
	move	$6,$4
	move	$7,$5
	mfc0	$8, $9
	lui	$11,%hi(allow)
	subu	$4,$8,$3
	lw	$2,%lo(allow)($11)
	addiu	$2,$2,100
	sltu	$5,$2,$4
	beql	$5,$0,$Lsample_sda_11
	 sltu	$4,$4,51
	jal	away
	 nop
$Lsample_sda_2:
	sw	$8,%lo(t_look)($9)
$Lsample_sda_3:
	sw	$0,%lo(allow)($11)
	move	$8,$0
	lui	$12,%hi(scl)
	lui	$13,%hi(sda)
	li	$14,8
	b	$Lsample_sda_5
	 li	$15,-1098907648
/* ack, block 1 */
$Lack_1:
	beql	$15,$0,$Lack_8
	 lw	$2,%lo(scl)($10)
	b	$Lack_2
	 nop
/* engine_serve, block 85 */
$Lengine_serve_85:
	andi	$15,$15,0x1
	beq	$15,$0,$Lengine_serve_126
	 lw	$3,%lo(sda)($18)
	jal	sda_rel
	 nop
	lw	$2,%lo(allow)($19)
$Lengine_serve_87:
	li	$4,1
	addiu	$2,$2,97
	jal	wait_scl
	 sw	$2,%lo(allow)($19)
	bne	$2,$0,$Lengine_serve_88
	 nop
/* engine_serve, block 127 */
	beq	$15,$0,$Lengine_serve_134
	 addiu	$5,$sp,16
	b	$Lengine_serve_128
	 nop
/* engine_serve, block 66 */
$Lengine_serve_66:
	addiu	$2,$2,1
	sw	$2,36($16)
	addiu	$2,$21,%lo(eff)
	sw	$2,48($sp)
	lbu	$7,%lo(eff)($21)
	b	$Lengine_serve_67
	 nop
/* engine_serve, block 150 */
$Lengine_serve_150:
	addiu	$2,$2,91
	bltz	$24,$Lengine_serve_121
	 sw	$2,%lo(allow)($19)
	jal	ack
	 nop
	bne	$2,$0,$Lengine_serve_121
	 lw	$2,%lo(allow)($19)
	addiu	$2,$2,133
	bne	$18,$0,$Lengine_serve_154
	 sw	$2,%lo(allow)($19)
	sb	$24,0($17)
	b	$Lengine_serve_117
	 li	$18,1
/* sample_sda, block 10 */
$Lsample_sda_10:
/* sample_sda, block 4 */
	jal	away
	 nop
	sw	$11,%lo(t_look)($9)
$Lsample_sda_5:
	lw	$2,%lo(scl)($12)
	and	$2,$10,$2
	bne	$2,$0,$Lsample_sda_6
	 lw	$31,20($sp)
/* sample_sda, block 15 */
$Lsample_sda_15:
	move	$2,$8
	jr	$31
	 addiu	$sp,$sp,24
/* engine_serve, block 41 */
$Lengine_serve_41:
	mfc0	$2, $9
	lw	$3,48($sp)
	subu	$2,$2,$10
	movn	$3,$9,$17
	sltu	$2,$3,$2
	beq	$2,$0,$Lengine_serve_17
	 li	$18,-1
	b	$Lengine_serve_42
	 nop
/* engine_serve, block 50 */
$Lengine_serve_50:
	sltu	$2,$2,2
	beq	$2,$0,$Lengine_serve_51
	 li	$2,-6
/* engine_serve, block 101 */
$Lengine_serve_101:
	jal	wait_stop
	 nop
	b	$Lengine_serve_122
	 lui	$3,%hi(sda)

	.type	away, @function
away:
	lui	$2,%hi(hdr)
	addiu	$2,$2,%lo(hdr)
	lui	$5,%hi(away_max)
	lw	$3,140($2)
	addiu	$3,$3,1
	sw	$3,140($2)
	lui	$3,%hi(away_last)
	sw	$4,%lo(away_last)($3)
	lw	$3,%lo(away_max)($5)
	sltu	$3,$3,$4
	bnel	$3,$0,$Laway_1
	 sw	$4,%lo(away_max)($5)
$Laway_1:
	lui	$5,%hi(away_bit)
	lw	$3,%lo(away_bit)($5)
	sltu	$3,$3,$4
	bnel	$3,$0,$Laway_2
	 sw	$4,%lo(away_bit)($5)
$Laway_2:
	lw	$3,144($2)
	sltu	$3,$3,$4
	bnel	$3,$0,$Laway_3
	 sw	$4,144($2)
$Laway_3:
	jr	$31
	 nop
/* rx_bits, block 10 */
$Lrx_bits_10:
	jal	away
	 nop
	and	$2,$23,$9
$Lrx_bits_11:
	bne	$2,$0,$Lrx_bits_12
	 sw	$8,%lo(t_look)($13)
/* rx_bits, block 16 */
$Lrx_bits_16:
	lui	$2,%hi(ack_early)
	lw	$12,%lo(ack_early)($2)
	beq	$12,$0,$Lrx_bits_17
	 lui	$2,%hi(away_max)
/* rx_bits, block 41 */
	lw	$4,%lo(away_max)($2)
	beql	$4,$0,$Lrx_bits_44
	 lw	$2,140($24)
	jal	lost
	 nop
	bne	$2,$0,$Lrx_bits_17
	 move	$12,$0
	lw	$2,140($24)
$Lrx_bits_44:
	beq	$20,$2,$Lrx_bits_46
	 lui	$2,%hi(away_last)
	lui	$3,%hi(ph)
	lw	$2,%lo(away_last)($2)
	lw	$3,%lo(ph)($3)
	addiu	$2,$2,60
	sltu	$2,$2,$3
	beq	$2,$0,$Lrx_bits_47
	 move	$12,$0
$Lrx_bits_46:
	li	$2,-1098907648
	li	$12,1
	sw	$21,328($2)
	b	$Lrx_bits_18
	 lw	$2,140($24)
/* look1, block 4 */
$Llook1_4:
	sw	$6,%lo(t_look)($8)
$Llook1_5:
	sw	$0,%lo(allow)($7)
	jr	$31
	 move	$2,$9

/* from here, 0x1420 in the image: what a read does not run: other devices' transfers, late joins, writes, errors, the start */
	.org	0x1360
/* join_decide, block 8 */
$Ljoin_decide_8:
	jr	$31
	 andi	$2,$4,0xff
$Ljoin_decide_9:
	li	$2,-1
	sll	$2,$2,$3
	nor	$2,$0,$2
	and	$2,$2,$4
	lui	$4,%hi(jt_pref)
	addiu	$4,$4,%lo(jt_pref)
	addu	$5,$5,$4
	lbu	$4,0($5)
	sll	$3,$4,$3
	jr	$31
	 or	$2,$2,$3
/* join_decide, block 11 */
$Ljoin_decide_11:
	jr	$31
	 li	$2,-5
/* sample_sda, block 14 */
$Lsample_sda_14:
	addiu	$2,$2,1
	b	$Lsample_sda_8
	 sw	$2,0($6)
/* wait_scl, block 12 */
$Lwait_scl_12:
	addiu	$2,$2,%lo(hdr)
	lw	$3,56($2)
	addiu	$3,$3,1
	sw	$3,56($2)
	li	$2,-1
	b	$Lwait_scl_13
	 nop
/* wait_stop, block 11 */
$Lwait_stop_11:
	lui	$2,%hi(hdr)
	addiu	$2,$2,%lo(hdr)
	lw	$3,56($2)
	addiu	$3,$3,1
	sw	$3,56($2)
	lw	$31,20($sp)
	b	$Lwait_stop_12
	 nop

	.type	be32, @function
be32:
	lwl	$2,0($4)
	jr	$31
	 lwr	$2,3($4)
/* bank_sync, block 1 */
$Lbank_sync_1:
	sb	$3,0($2)
	lui	$2,%hi(consec)
	addiu	$2,$2,%lo(consec)
	addu	$2,$4,$2
	sb	$0,0($2)
	lui	$2,%hi(eff)
	addiu	$2,$2,%lo(eff)
	addu	$2,$4,$2
	addiu	$4,$4,32
	sb	$3,0($2)
	lui	$2,%hi(hdr)
	sll	$4,$4,2
	addiu	$2,$2,%lo(hdr)
	addu	$2,$2,$4
	sw	$3,4($2)
	b	$Lbank_sync_2
	 nop
/* ours_at, block 2 */
$Lours_at_2:
	beq	$2,$0,$Lours_at_6
	 nop
	ori	$4,$4,0x80
	beq	$5,$4,$Lours_at_6
	 nop
	xor	$3,$3,$4
	jr	$31
	 sltu	$2,$3,1

	.type	follow_rise, @function
follow_rise:
	lui	$12,%hi(t_look)
	addiu	$sp,$sp,-24
	li	$11,393216
	lw	$13,%lo(t_look)($12)
	lui	$14,%hi(scl)
	sw	$31,20($sp)
	lui	$15,%hi(sda)
	addiu	$11,$11,6785
$Lfollow_rise_1:
	jal	look1
	 nop
	lw	$10,%lo(scl)($14)
	and	$3,$10,$2
	beq	$3,$0,$Lfollow_rise_7
	 lw	$3,%lo(sda)($15)
	and	$2,$2,$3
	beq	$2,$0,$Lfollow_rise_5
	 lw	$2,%lo(t_look)($12)
$Lfollow_rise_3:
	subu	$2,$2,$13
	sltu	$2,$2,$11
	bne	$2,$0,$Lfollow_rise_1
	 li	$2,1
$Lfollow_rise_4:
	lw	$31,20($sp)
	jr	$31
	 addiu	$sp,$sp,24
$Lfollow_rise_5:
	jal	look1
	 nop
	and	$10,$10,$2
	beql	$10,$0,$Lfollow_rise_3
	 lw	$2,%lo(t_look)($12)
	b	$Lfollow_rise_4
	 li	$2,1
$Lfollow_rise_7:
	b	$Lfollow_rise_4
	 move	$2,$0
/* rx_bits, block 14 */
$Lrx_bits_14:
	jal	away
	 nop
	and	$2,$23,$9
	b	$Lrx_bits_15
	 nop
/* rx_bits, block 24 */
$Lrx_bits_24:
	lw	$2,%lo(hdr+56)($2)
$Lrx_bits_25:
	lui	$3,%hi(hdr+56)
	addiu	$2,$2,1
	sw	$2,%lo(hdr+56)($3)
	b	$Lrx_bits_33
	 li	$10,-1
/* rx_bits, block 31 */
$Lrx_bits_31:
	lui	$2,%hi(away_last)
	jal	lost
	 lw	$4,%lo(away_last)($2)
	beq	$9,$0,$Lrx_bits_32
	 nop
/* rx_bits, block 35 */
	beq	$2,$0,$Lrx_bits_33
	 li	$10,-3
	jal	follow_rise
	 nop
	bne	$2,$0,$Lrx_bits_33
	 li	$10,-3
	lw	$2,128($24)
	li	$10,-6
	addiu	$2,$2,1
	b	$Lrx_bits_33
	 sw	$2,128($24)
/* rx_bits, block 40 */
$Lrx_bits_40:
	b	$Lrx_bits_25
	 lw	$2,56($24)
/* rx_bits, block 47 */
$Lrx_bits_47:
	lui	$2,%hi(away_last)
	b	$Lrx_bits_48
	 nop
/* rx_bits, block 58 */
$Lrx_bits_58:
	b	$Lrx_bits_33
	 li	$10,-3
/* ack, block 2 */
$Lack_2:
	bnel	$2,$0,$Lack_8
	 lw	$2,%lo(scl)($10)
	jal	sda_rel
	 nop
$Lack_4:
	lui	$2,%hi(hdr)
$Lack_5:
	addiu	$2,$2,%lo(hdr)
	lw	$3,128($2)
	addiu	$3,$3,1
	jal	wait_stop
	 sw	$3,128($2)
	b	$Lack_13
	 li	$15,-1
/* ack, block 10 */
$Lack_10:
	jal	sda_rel
	 nop
	b	$Lack_13
	 li	$15,-1

	.type	store, @function
store:
	addu	$5,$4,$5
	addu	$3,$4,$6
	lbu	$9,1($5)
	lbu	$3,641($3)
	xor	$2,$9,$7
	and	$2,$2,$3
	beq	$2,$0,$Lstore_2
	 xor	$7,$7,$2
	lui	$3,%hi(hdr)
	addiu	$3,$3,%lo(hdr)
	lw	$8,80($3)
	addiu	$8,$8,1
	sw	$8,80($3)
$Lstore_2:
	beq	$9,$7,$Lstore_4
	 nop
	srl	$2,$6,3
	addu	$4,$4,$2
	sb	$7,1($5)
	lbu	$3,897($4)
	andi	$6,$6,0x7
	li	$2,1
	sll	$2,$2,$6
	or	$2,$2,$3
	sb	$2,897($4)
$Lstore_4:
	jr	$31
	 nop
/* engine_serve, block 7 */
$Lengine_serve_7:
	lw	$4,84($16)
	b	$Lengine_serve_8
	 nop
/* engine_serve, block 10 */
$Lengine_serve_10:
	lw	$2,88($16)
	addiu	$2,$2,1
	sw	$2,88($16)
	b	$Lengine_serve_11
	 nop
/* engine_serve, block 21 */
$Lengine_serve_21:
	lw	$7,260($8)
	mfc0	$13, $9
	subu	$4,$13,$6
	sltu	$2,$4,101
	bnel	$2,$0,$Lengine_serve_23
	 and	$2,$11,$7
	jal	away
	 nop
	and	$2,$11,$7
$Lengine_serve_23:
	bne	$2,$0,$Lengine_serve_38
	 sw	$13,%lo(t_look)($20)
	b	$Lengine_serve_24
	 nop
/* engine_serve, block 33 */
$Lengine_serve_33:
	bne	$2,$3,$Lengine_serve_35
	 nop
	jal	wait_scl
	 nop
$Lengine_serve_35:
	jal	sda_rel
	 nop
	sw	$0,%lo(early)($23)
$Lengine_serve_36:
	lw	$2,128($16)
$Lengine_serve_37:
	addiu	$2,$2,1
	b	$Lengine_serve_101
	 sw	$2,128($16)
$Lengine_serve_38:
	and	$7,$12,$7
	sltu	$2,$0,$7
	beq	$17,$2,$Lengine_serve_17
	 nop
	bne	$7,$0,$Lengine_serve_49
	 li	$18,-3
	mfc0	$10, $9
	li	$fp,1
	move	$17,$0
	b	$Lengine_serve_41
	 nop
/* engine_serve, block 42 */
$Lengine_serve_42:
	b	$Lengine_serve_50
	 addiu	$2,$18,5
$Lengine_serve_43:
	sw	$2,36($sp)
	li	$2,2
	sw	$0,28($sp)
	sw	$0,40($sp)
	sw	$2,32($sp)
	move	$17,$0
	b	$Lengine_serve_25
	 move	$fp,$0
/* engine_serve, block 51 */
$Lengine_serve_51:
	beq	$18,$2,$Lengine_serve_101
	 nop
	b	$Lengine_serve_11
	 nop
/* engine_serve, block 54 */
$Lengine_serve_54:
	lw	$2,%lo(sr_whole)($2)
	bne	$2,$0,$Lengine_serve_11
	 nop
	b	$Lengine_serve_37
	 lw	$2,128($16)
/* engine_serve, block 60 */
$Lengine_serve_60:
	b	$Lengine_serve_59
	 sw	$0,32($sp)
$Lengine_serve_61:
	addiu	$2,$2,1
	b	$Lengine_serve_49
	 sw	$2,64($16)
/* engine_serve, block 63 */
$Lengine_serve_63:
	lw	$2,60($16)
	addiu	$2,$2,1
	beq	$17,$0,$Lengine_serve_65
	 sw	$2,60($16)
	lw	$2,92($16)
	addiu	$2,$2,1
	sw	$2,92($16)
$Lengine_serve_65:
	lw	$2,36($16)
	b	$Lengine_serve_66
	 nop
/* engine_serve, block 68 */
$Lengine_serve_68:
	lw	$2,48($sp)
	lbu	$2,1($2)
	bne	$24,$2,$Lengine_serve_90
	 xori	$3,$7,0x80
	li	$25,1
	b	$Lengine_serve_70
	 nop
/* engine_serve, block 77 */
$Lengine_serve_77:
	lbu	$2,128($17)
	beql	$2,$0,$Lengine_serve_83
	 addu	$4,$17,$4
	addiu	$4,$2,-112
	sltu	$4,$4,3
	beql	$4,$0,$Lengine_serve_84
	 li	$fp,170
	lw	$4,972($17)
	move	$5,$4
	ins	$5,$0,4,1
	beq	$5,$0,$Lengine_serve_125
	 li	$5,21
	beq	$4,$5,$Lengine_serve_125
	 andi	$2,$2,0xf
	addiu	$2,$2,1
	sll	$2,$2,7
	addu	$4,$2,$3
	b	$Lengine_serve_82
	 nop
/* engine_serve, block 88 */
$Lengine_serve_88:
	jal	sda_rel
	 nop
	lw	$2,152($16)
	addiu	$2,$2,1
	b	$Lengine_serve_121
	 sw	$2,152($16)
	b	$Lengine_serve_70
	 move	$25,$0
$Lengine_serve_90:
	sltu	$3,$3,127
	beq	$3,$0,$Lengine_serve_92
	 xori	$3,$2,0x80
	andi	$7,$7,0x7f
	beq	$24,$7,$Lengine_serve_95
	 move	$25,$0
$Lengine_serve_92:
	sltu	$3,$3,127
	beql	$3,$0,$Lengine_serve_100
	 lw	$2,44($16)
	andi	$2,$2,0x7f
	bnel	$24,$2,$Lengine_serve_100
	 lw	$2,44($16)
	li	$25,1
$Lengine_serve_95:
	jal	wait_scl
	 li	$4,1
	bne	$2,$0,$Lengine_serve_122
	 lui	$3,%hi(sda)
	addiu	$5,$sp,16
	jal	sample_sda
	 addiu	$4,$sp,44
	jal	addr_lost
	 move	$7,$2
	bnel	$2,$0,$Lengine_serve_102
	 lw	$2,128($16)
	slt	$2,$7,2
	beq	$2,$0,$Lengine_serve_103
	 lw	$2,16($sp)
$Lengine_serve_98:
	addiu	$25,$25,28
$Lengine_serve_99:
	sll	$25,$25,2
	addu	$25,$16,$25
	lw	$2,0($25)
	addiu	$2,$2,1
	b	$Lengine_serve_105
	 sw	$2,0($25)
$Lengine_serve_100:
	addiu	$2,$2,1
	sw	$2,44($16)
	b	$Lengine_serve_101
	 nop
/* engine_serve, block 102 */
$Lengine_serve_102:
	addiu	$2,$2,1
	b	$Lengine_serve_98
	 sw	$2,128($16)
$Lengine_serve_103:
	bnel	$7,$2,$Lengine_serve_107
	 lw	$2,44($sp)
	lui	$2,%hi(consec)
	addiu	$2,$2,%lo(consec)
	addu	$2,$25,$2
	sb	$0,0($2)
	addiu	$2,$25,26
	sll	$2,$2,2
	addu	$2,$16,$2
	lw	$3,0($2)
	addiu	$3,$3,1
	sw	$3,0($2)
	lw	$2,48($sp)
	addu	$2,$2,$25
	addiu	$25,$25,32
	sll	$25,$25,2
	addu	$25,$16,$25
	sb	$24,0($2)
	sw	$24,4($25)
$Lengine_serve_105:
	lw	$2,%lo(allow)($19)
$Lengine_serve_106:
	addiu	$2,$2,90
	b	$Lengine_serve_101
	 sw	$2,%lo(allow)($19)
$Lengine_serve_107:
	bnel	$7,$2,$Lengine_serve_99
	 addiu	$25,$25,28
	lw	$2,%lo(addr_whole)($fp)
	beql	$2,$0,$Lengine_serve_99
	 addiu	$25,$25,28
	addiu	$2,$25,24
	sll	$2,$2,2
	addu	$2,$16,$2
	lw	$3,0($2)
	addiu	$3,$3,1
	sw	$3,0($2)
	lui	$3,%hi(consec)
	addiu	$3,$3,%lo(consec)
	addu	$3,$25,$3
	lbu	$2,0($3)
	addiu	$2,$2,1
	andi	$2,$2,0x00ff
	sb	$2,0($3)
	sltu	$2,$2,2
	bnel	$2,$0,$Lengine_serve_106
	 lw	$2,%lo(allow)($19)
	lw	$2,48($sp)
	li	$3,-1
	addu	$2,$2,$25
	addiu	$25,$25,32
	sll	$25,$25,2
	addu	$25,$16,$25
	sb	$3,0($2)
	li	$2,255
	b	$Lengine_serve_105
	 sw	$2,4($25)
/* engine_serve, block 114 */
$Lengine_serve_114:
	lw	$2,56($sp)
	lbu	$2,1($2)
	or	$7,$7,$2
	seb	$7,$7
	bgezl	$7,$Lengine_serve_72
	 lw	$2,40($16)
	b	$Lengine_serve_37
	 lw	$2,128($16)
/* engine_serve, block 121 */
$Lengine_serve_121:
	lui	$3,%hi(sda)
	b	$Lengine_serve_122
	 nop
/* engine_serve, block 123 */
$Lengine_serve_123:
	and	$2,$2,$3
	bne	$2,$0,$Lengine_serve_15
	 nop
	b	$Lengine_serve_11
	 nop
$Lengine_serve_125:
	b	$Lengine_serve_84
	 li	$fp,170
/* engine_serve, block 129 */
$Lengine_serve_129:
	beq	$2,$0,$Lengine_serve_134
	 lw	$12,%lo(t_look)($20)
$Lengine_serve_130:
	jal	look1
	 nop
	lw	$10,%lo(scl)($22)
	and	$3,$2,$10
	beq	$3,$0,$Lengine_serve_142
	 lw	$3,%lo(sda)($18)
	and	$2,$2,$3
	beql	$2,$0,$Lengine_serve_140
	 lw	$3,%lo(t_look)($20)
	jal	look1
	 nop
	and	$10,$10,$2
	beq	$10,$0,$Lengine_serve_140
	 lw	$3,%lo(t_look)($20)
	jal	follow_rise
	 nop
	bne	$2,$0,$Lengine_serve_122
	 lui	$3,%hi(sda)
	b	$Lengine_serve_134
	 nop
/* engine_serve, block 139 */
$Lengine_serve_139:
	b	$Lengine_serve_122
	 lui	$3,%hi(sda)
$Lengine_serve_140:
	lw	$2,48($sp)
	subu	$3,$3,$12
	sltu	$3,$3,$2
	bne	$3,$0,$Lengine_serve_130
	 nop
	lw	$2,56($16)
	addiu	$2,$2,1
	b	$Lengine_serve_121
	 sw	$2,56($16)
$Lengine_serve_142:
	jal	addr_lost
	 nop
	bne	$2,$0,$Lengine_serve_144
	 slt	$11,$11,2
	beq	$11,$0,$Lengine_serve_145
	 addiu	$2,$25,30
$Lengine_serve_144:
	lw	$2,128($16)
	addiu	$2,$2,1
	b	$Lengine_serve_134
	 sw	$2,128($16)
$Lengine_serve_145:
	sll	$2,$2,2
	addu	$2,$16,$2
	andi	$24,$24,0x00ff
	lw	$3,0($2)
	ori	$24,$24,0x80
	addiu	$3,$3,1
	sw	$3,0($2)
	lui	$2,%hi(consec)
	addiu	$2,$2,%lo(consec)
	addu	$2,$25,$2
	sb	$0,0($2)
	addiu	$2,$21,%lo(eff)
	addu	$2,$25,$2
	addiu	$25,$25,32
	sll	$25,$25,2
	addu	$25,$16,$25
	sb	$24,0($2)
	b	$Lengine_serve_101
	 sw	$24,4($25)
/* engine_serve, block 147 */
$Lengine_serve_147:
	li	$2,1
	b	$Lengine_serve_121
	 sb	$2,963($17)
/* engine_serve, block 149 */
$Lengine_serve_149:
	li	$2,1
	b	$Lengine_serve_101
	 sb	$2,963($17)
/* engine_serve, block 154 */
$Lengine_serve_154:
	lw	$2,52($sp)
	li	$3,80
	lbu	$10,0($17)
	lbu	$2,0($2)
	addiu	$18,$18,1
	andi	$2,$2,0x7f
	bne	$2,$3,$Lengine_serve_161
	 andi	$7,$24,0x00ff
	lw	$2,76($16)
	li	$3,32
	beq	$2,$3,$Lengine_serve_159
	 li	$3,21
	beq	$2,$3,$Lengine_serve_159
	 li	$3,16
	bne	$2,$3,$Lengine_serve_165
	 addiu	$6,$10,1
	seb	$2,$10
	bgezl	$2,$Lengine_serve_166
	 sb	$6,0($17)
$Lengine_serve_159:
	move	$6,$10
$Lengine_serve_160:
	b	$Lengine_serve_185
	 move	$5,$10
$Lengine_serve_161:
	addiu	$2,$10,-123
	sltu	$2,$2,4
	beql	$2,$0,$Lengine_serve_171
	 li	$2,110
	addu	$2,$17,$10
	addiu	$4,$17,964
	jal	be32
	 sb	$7,841($2)
	move	$3,$2
	li	$2,2121596928
	addiu	$2,$2,23887
	bne	$3,$2,$Lengine_serve_167
	 li	$2,32
$Lengine_serve_163:
	sw	$2,972($17)
	sb	$2,127($17)
	sw	$2,76($16)
	li	$2,-1098907648
	li	$3,4
	sw	$3,324($2)
$Lengine_serve_164:
	addiu	$6,$10,1
$Lengine_serve_165:
	sb	$6,0($17)
$Lengine_serve_166:
	lw	$2,52($16)
	addiu	$2,$2,1
	b	$Lengine_serve_117
	 sw	$2,52($16)
$Lengine_serve_167:
	jal	be32
	 addiu	$4,$17,377
	beq	$3,$2,$Lengine_serve_163
	 li	$2,16
	jal	be32
	 addiu	$4,$17,381
	bnel	$3,$2,$Lengine_serve_170
	 li	$2,-1098907648
	b	$Lengine_serve_163
	 li	$2,21
$Lengine_serve_170:
	li	$3,4
	sw	$0,972($17)
	sb	$0,127($17)
	sw	$0,76($16)
	sw	$3,320($2)
	b	$Lengine_serve_165
	 addiu	$6,$10,1
$Lengine_serve_171:
	bnel	$10,$2,$Lengine_serve_176
	 li	$2,127
	lbu	$3,751($17)
	andi	$3,$3,0x40
	beq	$3,$0,$Lengine_serve_175
	 lbu	$2,111($17)
	xor	$2,$2,$7
	andi	$2,$2,0x40
	beq	$2,$0,$Lengine_serve_165
	 addiu	$6,$10,1
	lw	$2,80($16)
	addiu	$2,$2,1
	b	$Lengine_serve_165
	 sw	$2,80($16)
$Lengine_serve_175:
	andi	$2,$2,0xbf
	andi	$7,$7,0x40
	or	$2,$2,$7
	sb	$2,111($17)
	lbu	$2,910($17)
	ori	$2,$2,0x40
	b	$Lengine_serve_164
	 sb	$2,910($17)
$Lengine_serve_176:
	bne	$10,$2,$Lengine_serve_180
	 lbu	$5,128($17)
	lbu	$2,768($17)
	xor	$5,$5,$7
	and	$5,$5,$2
	beq	$5,$0,$Lengine_serve_179
	 xor	$5,$5,$7
	lw	$2,80($16)
	addiu	$2,$2,1
	sw	$2,80($16)
$Lengine_serve_179:
	b	$Lengine_serve_164
	 sb	$5,128($17)
$Lengine_serve_180:
	lw	$2,972($17)
	li	$3,32
	bnel	$2,$3,$Lengine_serve_186
	 li	$3,21
	seb	$2,$10
	bgez	$2,$Lengine_serve_160
	 move	$6,$10
	beql	$5,$0,$Lengine_serve_185
	 move	$5,$10
	addiu	$2,$5,-112
	sltu	$2,$2,3
	beql	$2,$0,$Lengine_serve_165
	 addiu	$6,$10,1
	andi	$5,$5,0xf
	addiu	$5,$5,1
	sll	$5,$5,7
	move	$6,$10
	addu	$5,$5,$10
$Lengine_serve_185:
	jal	store
	 move	$4,$17
	b	$Lengine_serve_165
	 addiu	$6,$10,1
$Lengine_serve_186:
	bnel	$2,$3,$Lengine_serve_191
	 li	$3,16
	seb	$2,$10
	bgez	$2,$Lengine_serve_160
	 move	$6,$10
	bne	$5,$0,$Lengine_serve_165
	 addiu	$6,$10,1
	li	$2,230
	bne	$10,$2,$Lengine_serve_160
	 move	$6,$10
	b	$Lengine_serve_165
	 addiu	$6,$10,1
$Lengine_serve_191:
	bne	$2,$3,$Lengine_serve_165
	 addiu	$6,$10,1
	seb	$2,$10
	bgezl	$2,$Lengine_serve_166
	 sb	$6,0($17)
	bnel	$5,$0,$Lengine_serve_166
	 sb	$6,0($17)
	b	$Lengine_serve_160
	 move	$6,$10
/* engine_step, block 3 */
$Lengine_step_3:
	lw	$4,%lo(scl)($4)
	and	$3,$3,$4
	bne	$3,$0,$Lengine_step_5
	 move	$4,$0
	b	$Lengine_step_4
	 nop

	.type	engine_main, @function
engine_main:
	addiu	$sp,$sp,-24
	li	$2,-1625292800
	li	$3,-256
	li	$4,1
	lui	$11,%hi(JP)
	sw	$31,20($sp)
	sh	$3,1474($2)
	sb	$4,2449($2)
	sh	$3,2450($2)
	lui	$4,%hi(jt_late)
	lui	$3,%hi(jt_own)
	sb	$0,1473($2)
	sw	$0,1476($2)
	sb	$0,1480($2)
	sw	$0,1484($2)
	sw	$0,2452($2)
	sb	$0,2456($2)
	sw	$0,2460($2)
	addiu	$3,$3,%lo(jt_own)
	addiu	$4,$4,%lo(jt_late)
	move	$8,$0
	li	$13,9
	li	$14,1
	addiu	$11,$11,%lo(JP)
	li	$15,2
	li	$25,10
$Lengine_main_1:
	move	$10,$4
	move	$9,$3
	b	$Lengine_main_10
	 move	$2,$0
/* engine_main, block 4 */
$Lengine_main_4:
	bnel	$24,$2,$Lengine_main_8
	 addiu	$5,$5,1
	sll	$24,$14,$5
$Lengine_main_6:
	or	$12,$24,$12
$Lengine_main_7:
	or	$6,$6,$24
	addiu	$5,$5,1
	b	$Lengine_main_8
	 nop
/* engine_main, block 9 */
$Lengine_main_9:
	addiu	$5,$2,1
	sh	$12,0($9)
	sh	$6,0($10)
	addiu	$9,$9,2
	addiu	$10,$10,2
	beq	$5,$15,$Lengine_main_14
	 li	$2,1
$Lengine_main_10:
	move	$7,$8
	move	$6,$0
	move	$12,$0
	b	$Lengine_main_2
	 move	$5,$0
/* engine_main, block 12 */
$Lengine_main_12:
	bnel	$2,$14,$Lengine_main_8
	 addiu	$5,$5,1
	b	$Lengine_main_7
	 sll	$24,$2,$5
$Lengine_main_14:
	addiu	$8,$8,1
	addiu	$3,$3,4
	bne	$8,$25,$Lengine_main_1
	 addiu	$4,$4,4
	lui	$7,%hi(JP)
	lui	$6,%hi(jt_pref)
	move	$3,$0
	addiu	$7,$7,%lo(JP)
	addiu	$6,$6,%lo(jt_pref)
	li	$8,10
$Lengine_main_16:
	move	$2,$0
	b	$Lengine_main_18
	 li	$4,1
$Lengine_main_17:
	sll	$2,$2,1
	lbu	$5,0($5)
	addiu	$4,$4,1
	xori	$9,$5,0x2
	movz	$5,$0,$9
	or	$2,$5,$2
$Lengine_main_18:
	sltu	$5,$4,$3
	bnel	$5,$0,$Lengine_main_17
	 addu	$5,$7,$4
	addu	$4,$6,$3
	addiu	$3,$3,1
	bne	$3,$8,$Lengine_main_16
	 sb	$2,0($4)
	lui	$4,%hi(req)
	li	$3,-1
	sh	$3,%lo(req)($4)
	lui	$2,%hi(hdr)
	lui	$4,%hi(consec)
	addiu	$2,$2,%lo(hdr)
	lui	$5,%hi(eff)
	sh	$0,%lo(consec)($4)
	li	$4,255
	sw	$4,132($2)
	sw	$4,136($2)
	li	$4,-1625292800
	sh	$3,%lo(eff)($5)
	sw	$3,148($2)
	addiu	$5,$4,512
	move	$3,$0
	addiu	$4,$4,1488
	li	$6,640
	b	$Lengine_main_21
	 nop
/* engine_main, block 22 */
$Lengine_main_22:
	lw	$3,1952($5)
	li	$4,1
	lui	$6,%hi(sda)
	sll	$3,$4,$3
	sw	$3,%lo(sda)($6)
	lw	$5,1956($5)
	sll	$4,$4,$5
	lui	$5,%hi(scl)
	or	$3,$3,$4
	sw	$4,%lo(scl)($5)
	li	$4,-1098907648
	sw	$3,332($4)
	lw	$3,28($2)
	addiu	$3,$3,1
	sw	$3,28($2)
	b	$Lengine_main_23
	 nop

	.globl	engine_serve
	.globl	engine_step
	.globl	engine_main
	.local	addr_whole
	.comm	addr_whole,4,4
	.local	consec
	.comm	consec,2,4
	.local	eff
	.comm	eff,2,4
	.local	req
	.comm	req,2,4
	.local	ph_seen
	.comm	ph_seen,4,4
	.local	ph
	.comm	ph,8,4
	.local	t_edge
	.comm	t_edge,4,4
	.local	away_last
	.comm	away_last,4,4
	.local	away_max
	.comm	away_max,4,4
	.local	t_fall0
	.comm	t_fall0,4,4
	.local	away_bit
	.comm	away_bit,4,4
	.local	allow
	.comm	allow,4,4
	.local	t_look
	.comm	t_look,4,4
	.local	early
	.comm	early,4,4
	.local	ack_early
	.comm	ack_early,4,4
	.local	sr_whole
	.comm	sr_whole,4,4
	.local	scl
	.comm	scl,4,4
	.local	sda
	.comm	sda,4,4
	.local	jt_pref
	.comm	jt_pref,10,4
	.local	jt_late
	.comm	jt_late,40,4
	.local	jt_own
	.comm	jt_own,40,4
	.rdata
	.type	JP, @object
	.size	JP, 9
JP:
	.ascii	"\000\001\000\001\000\000\000\002\002"
