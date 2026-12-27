/* ESP32-P4 rev v3 (xespv) PIE int8 dot-product kernels for sanoTTS-jp.
 * Placed in IRAM (.iram1) for zero PSRAM XIP instruction cache misses.
 * Avoids q3 (ESP-IDF v5.5.x portasm.S does not save q3) and esp.lp.setup.
 */
#if defined(ESP_PLATFORM)
#include "sdkconfig.h"
#if CONFIG_IDF_TARGET_ESP32P4

    .section .iram1.saan_pie_p4, "ax", @progbits
    .option norvc

/* int32_t saan_dot_i8_pie_p4(const int8_t *a, const int8_t *b, int n)
 * a, b: 16-byte aligned; n: multiple of 16.
 */
    .global saan_dot_i8_pie_p4
    .type   saan_dot_i8_pie_p4, @function
    .balign 4
saan_dot_i8_pie_p4:
    esp.zero.xacc
    srli    t0, a2, 4
    beqz    t0, .Ldot_done
    esp.vld.128.ip  q0, a0, 16
    esp.vld.128.ip  q1, a1, 16
    addi    t0, t0, -1
    beqz    t0, .Ldot_last
.Ldot_loop:
    esp.vmulas.s8.xacc.ld.ip q0, a0, 16, q0, q1
    esp.vld.128.ip  q1, a1, 16
    addi    t0, t0, -1
    bnez    t0, .Ldot_loop
.Ldot_last:
    esp.vmulas.s8.xacc q0, q1
.Ldot_done:
    esp.movx.r.xacc.l a0
    ret
    .size   saan_dot_i8_pie_p4, .-saan_dot_i8_pie_p4

/* int saan_dot_rows_i8_pie_p4(int32_t *out, const int8_t *w, const int8_t *a, int cinp, int n)
 * Weight-stationary dot product for m = cinp/16 in 1..5 (covers 95.1% of sanoTTS-jp dots).
 * Uses only q0, q1, q2, q4, q5 (weights) and q6, q7 (activations) -- never touches q3.
 * Returns 1 if handled, 0 otherwise.
 */
    .global saan_dot_rows_i8_pie_p4
    .type   saan_dot_rows_i8_pie_p4, @function
    .balign 4
saan_dot_rows_i8_pie_p4:
    blez    a4, .Lrows_ok
    srli    t1, a3, 4
    li      t2, 1
    beq     t1, t2, .Lm1
    li      t2, 2
    beq     t1, t2, .Lm2
    li      t2, 3
    beq     t1, t2, .Lm3
    li      t2, 4
    beq     t1, t2, .Lm4
    li      t2, 5
    beq     t1, t2, .Lm5
    li      a0, 0
    ret

.Lm1:
    esp.vld.128.ip q0, a1, 16
.Lm1_loop:
    esp.zero.xacc
    esp.vld.128.ip q6, a2, 16
    esp.vmulas.s8.xacc q0, q6
    esp.movx.r.xacc.l a5
    sw      a5, 0(a0)
    addi    a0, a0, 4
    addi    a4, a4, -1
    bnez    a4, .Lm1_loop
    j       .Lrows_ok

.Lm2:
    esp.vld.128.ip q0, a1, 16
    esp.vld.128.ip q1, a1, 16
.Lm2_loop:
    esp.zero.xacc
    esp.vld.128.ip q6, a2, 16
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q0, q6
    esp.vmulas.s8.xacc q1, q7
    esp.movx.r.xacc.l a5
    sw      a5, 0(a0)
    addi    a0, a0, 4
    addi    a4, a4, -1
    bnez    a4, .Lm2_loop
    j       .Lrows_ok

.Lm3:
    esp.vld.128.ip q0, a1, 16
    esp.vld.128.ip q1, a1, 16
    esp.vld.128.ip q2, a1, 16
.Lm3_loop:
    esp.zero.xacc
    esp.vld.128.ip q6, a2, 16
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q0, q6
    esp.vmulas.s8.xacc.ld.ip q6, a2, 16, q1, q7
    esp.vmulas.s8.xacc q2, q6
    esp.movx.r.xacc.l a5
    sw      a5, 0(a0)
    addi    a0, a0, 4
    addi    a4, a4, -1
    bnez    a4, .Lm3_loop
    j       .Lrows_ok

.Lm4:
    esp.vld.128.ip q0, a1, 16
    esp.vld.128.ip q1, a1, 16
    esp.vld.128.ip q2, a1, 16
    esp.vld.128.ip q4, a1, 16
.Lm4_loop:
    esp.zero.xacc
    esp.vld.128.ip q6, a2, 16
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q0, q6
    esp.vmulas.s8.xacc.ld.ip q6, a2, 16, q1, q7
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q2, q6
    esp.vmulas.s8.xacc q4, q7
    esp.movx.r.xacc.l a5
    sw      a5, 0(a0)
    addi    a0, a0, 4
    addi    a4, a4, -1
    bnez    a4, .Lm4_loop
    j       .Lrows_ok

.Lm5:
    esp.vld.128.ip q0, a1, 16
    esp.vld.128.ip q1, a1, 16
    esp.vld.128.ip q2, a1, 16
    esp.vld.128.ip q4, a1, 16
    esp.vld.128.ip q5, a1, 16
.Lm5_loop:
    esp.zero.xacc
    esp.vld.128.ip q6, a2, 16
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q0, q6
    esp.vmulas.s8.xacc.ld.ip q6, a2, 16, q1, q7
    esp.vmulas.s8.xacc.ld.ip q7, a2, 16, q2, q6
    esp.vmulas.s8.xacc.ld.ip q6, a2, 16, q4, q7
    esp.vmulas.s8.xacc q5, q6
    esp.movx.r.xacc.l a5
    sw      a5, 0(a0)
    addi    a0, a0, 4
    addi    a4, a4, -1
    bnez    a4, .Lm5_loop

.Lrows_ok:
    li      a0, 1
    ret
    .size   saan_dot_rows_i8_pie_p4, .-saan_dot_rows_i8_pie_p4

#endif
#endif
