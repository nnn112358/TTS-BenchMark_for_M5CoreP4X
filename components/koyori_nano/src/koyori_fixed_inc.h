// SPDX-License-Identifier: Apache-2.0
// Fixed-point integer A34 + Pulse DDSP path from Koyori-TTS-Nano (kyoro PR #3 / yossy79 v2.0.3),
// reusing a34:: weights (zero flash duplication) with on-demand internal SRAM state (zero idle SRAM).
#pragma once

namespace koyori_fixed {

[[gnu::always_inline]] static inline int32_t mulh(int32_t a, int32_t b) { return int32_t((int64_t(a) * b) >> 32); }
[[gnu::always_inline]] static inline int32_t mulq(int32_t a, int32_t b, int bits) { return int32_t((int64_t(a) * b) >> bits); }

static int32_t toFixed(float x, int bits) {
    uint32_t u;
    memcpy(&u, &x, 4);
    const int e = int(u >> 23 & 255) - 150 + bits;
    int32_t m = (u & 0x7fffff) | 0x800000;
    if (!(u & 0x7f800000) || e < -24) m = 0;
    else if (e > 7) m = 0x7fffff80;
    else m = e >= 0 ? m << e : (m + (1 << (-e - 1))) >> -e;
    return u >> 31 ? -m : m;
}

constexpr int Max = koyori::maxPhones;
constexpr float log2e = 1.4426950408889634f;
constexpr int32_t one = 1 << 20;

struct Row {
    float hz;
    int32_t voiced[12], level[257], peak;
};
struct Packed {
    int32_t q[96];
    int bits;
};

struct State {
    float input[Max][18];
    int32_t H[Max][96], T[Max][96];
    int duration[Max], phones, phone, frame;
    int32_t points[5][76], pros[5][2], fast[2][4][30], env[3][257];
    int32_t basisQ[257], expandQ[257], baselineQ[257], sdQ[48], smQ[48], fdQ[30], fmQ[30], exp2Table[257];
    float basisTop, expandTop;
    Packed packed;
    alignas(16) int32_t fft[514];
    int32_t sn[129], win[256], wind[512], mix[257], g[257], w[257], acc[768];
    uint8_t ix[257], reversed[256];
    Row row;
};

static float relative(const float *x, int32_t *q) {
    const float top = *std::max_element(x, x + 257);
    for (int k = 0; k < 257; k++) q[k] = toFixed(x[k] / top, 31);
    return top;
}

static void initTables(State &st) {
    st.basisTop = relative(a34::basis_scale, st.basisQ);
    st.expandTop = relative(a34::expand_scale, st.expandQ);
    for (int k = 0; k < 257; k++) {
        st.baselineQ[k] = toFixed(a34::baseline[k] * log2e, 20);
        st.exp2Table[k] = toFixed(exp2f(-k / 256.f), 30);
    }
    for (int k = 0; k < 48; k++) {
        st.sdQ[k] = toFixed(a34::sd[k], 24);
        st.smQ[k] = toFixed(a34::sm[k], 20);
    }
    for (int k = 0; k < 30; k++) {
        st.fdQ[k] = toFixed(a34::fd[k], 24);
        st.fmQ[k] = toFixed(a34::fm[k], 20);
    }
    for (int j = 0; j <= 128; j++) st.sn[j] = toFixed(sinf(j * pi / 256), 31);
    for (int k = 0; k < 256; k++) {
        st.win[k] = toFixed(.5f - .5f * cosf(k * tau / 256), 31);
        st.reversed[k] = k ? st.reversed[k / 2] / 2 | (k & 1) << 7 : 0;
    }
    for (int k = 0; k <= 256; k++) {
        st.ix[k] = a34::bandIndex[k];
        st.w[k] = toFixed(a34::bandWeight[k], 31);
    }
}

[[gnu::always_inline]] static inline int32_t exp2Down(const State &st, int32_t x) {
    const int32_t f = x & (one - 1), *t = st.exp2Table + (f >> 12);
    return (t[0] - ((t[0] - t[1]) >> 6) * (f & 4095) / 64) >> (x >> 20);
}

static int32_t sigmoid(const State &st, int32_t x) {
    const int32_t y = mulq(min(int32_t(abs(x)), 20 * one), int32_t(log2e * one), 20);
    const int32_t v = (0xffffffffu / ((uint32_t(1 << 30) + exp2Down(st, y)) >> 15)) << 13;
    return x < 0 ? (1 << 30) - v : v;
}

static const Packed &pack(State &st, const int32_t *x, int n) {
    Packed &p = st.packed;
    const int width = n > 48 ? 17 : n > 16 ? 18 : 20;
    int32_t top = 1;
    for (int i = 0; i < n; i++) top |= abs(x[i]);
    const int shift = max(0, 32 - __builtin_clz(top) - width), half = (1 << shift) >> 1;
    const int32_t limit = (1 << width) - 1;
    for (int i = 0; i < n; i++) p.q[i] = min((x[i] + half) >> shift, limit);
    p.bits = 20 - shift;
    return p;
}

static inline int32_t dot(const int8_t *q, const int32_t *x, int n) {
    int32_t a = 0;
    for (const int8_t *end = q + n; q != end; q += 8, x += 8) {
        int32_t q0 = q[0], x0 = x[0], q1 = q[1], x1 = x[1], q2 = q[2], x2 = x[2], q3 = q[3], x3 = x[3];
        a += q0 * x0; a += q1 * x1; a += q2 * x2; a += q3 * x3;
        q0 = q[4]; x0 = x[4]; q1 = q[5]; x1 = x[5]; q2 = q[6]; x2 = x[6]; q3 = q[7]; x3 = x[7];
        a += q0 * x0; a += q1 * x1; a += q2 * x2; a += q3 * x3;
    }
    return a;
}

static int encode(State &st, int count, float speed) {
    int32_t scale[96], bias[96], dw[288], db[96], nw[96], nb[96];
    st.phones = count;
    for (int j = 0; j < 96; j++) {
        scale[j] = toFixed(a34::ac_weight_scale[j], 36);
        bias[j] = toFixed(a34::ac_bias[j], 20);
    }
    for (int i = 0; i < count; i++) {
        const int id = (int)st.input[i][0];
        if (id < 0 || id >= 40) return 0;
        int32_t x[17];
        for (int j = 1; j < 18; j++)
            x[j - 1] = toFixed(constrain((st.input[i][j] - a34::input_mu[j]) / a34::input_std[j], -4.f, 4.f), 16);
        const int32_t emb = toFixed(a34::emb_weight_scale[id], 36);
        for (int j = 0; j < 96; j++) {
            const int8_t *v = a34::ac_weight + j * 17;
            st.H[i][j] = mulq(a34::emb_weight[id * 96 + j], emb, 16) + bias[j] +
                         mulh(dot(v, x, 16) + v[16] * x[16], scale[j]);
        }
    }
    for (int l = 0; l < 8; l++) {
        const a34::Layer &p = a34::layers[l];
        const int step = 1 << (l % 4);
        for (int j = 0; j < 288; j++) dw[j] = toFixed(p.dw[j], 28);
        for (int j = 0; j < 96; j++) {
            db[j] = toFixed(p.db[j], 20);
            scale[j] = toFixed(p.scale[j], 36);
            bias[j] = toFixed(p.bias[j], 20);
            nw[j] = toFixed(p.nw[j], 28);
            nb[j] = toFixed(p.nb[j], 20);
        }
        for (int i = 0; i < count; i++)
            for (int j = 0; j < 96; j++) {
                const int32_t *v = dw + 3 * j;
                int64_t a = int64_t(st.H[i][j]) * v[1];
                if (i >= step) a += int64_t(st.H[i - step][j]) * v[0];
                if (i + step < count) a += int64_t(st.H[i + step][j]) * v[2];
                st.T[i][j] = db[j] + int32_t(a >> 28);
            }
        for (int i = 0; i < count; i++) {
            const Packed &x = pack(st, st.T[i], 96);
            int32_t avg = 0;
            for (int j = 0; j < 96; j++) {
                st.H[i][j] += max(int32_t(0), bias[j] + mulq(dot(p.weight + 96 * j, x.q, 96), scale[j], 16 + x.bits));
                avg += st.H[i][j];
            }
            avg /= 96;
            int64_t var = 0;
            for (int32_t &v : st.H[i]) {
                v -= avg;
                var += int64_t(v) * v;
            }
            const int32_t inv = toFixed(1 / sqrtf(ldexpf(float(var), -40) / 96 + 1e-5f), 22);
            for (int j = 0; j < 96; j++) st.H[i][j] = mulq(mulq(st.H[i][j], inv, 22), nw[j], 28) + nb[j];
        }
    }
    int n = 0;
    for (int i = 0; i < count; i++) {
        const Packed &x = pack(st, st.H[i], 96);
        const float d = expf(2.6f + a34::dur_bias[0] + a34::dur_weight_scale[0] * ldexpf(dot(a34::dur_weight, x.q, 96), -x.bits));
        st.duration[i] = constrain((int)nearbyintf(d / speed), 1, 180);
        n += st.duration[i];
    }
    st.phone = st.frame = 0;
    return n;
}

static void readPhone(State &st) {
    const Packed &x = pack(st, st.H[st.phone], 96);
    auto read = [&](const int8_t *w, float scale, float bias) {
        return toFixed(bias, 20) + mulq(dot(w, x.q, 96), toFixed(scale, 36), 16 + x.bits);
    };
    for (int k = 0; k < 380; k++)
        st.points[k / 76][k % 76] = read(a34::points_weight + 96 * k, a34::points_weight_scale[k], a34::points_bias[k]);
    for (int k = 0; k < 10; k++)
        st.pros[k / 2][k % 2] = read(a34::pros_weight + 96 * k, a34::pros_weight_scale[k], a34::pros_bias[k]);
}

[[gnu::always_inline]] static inline int32_t scaled(int32_t x, int32_t row, int32_t gain) {
    return mulq(mulh(x, row), gain, 16);
}

static void group(State &st, int g) {
    int32_t s[48] = {}, avg[16] = {};
    auto &q = st.fast[g % 2];
    for (int j = 0; j < 4; j++) {
        if (st.frame == 0) readPhone(st);
        const int span = max(1, st.duration[st.phone] - 1), i = min(3, 4 * st.frame / span);
        const int32_t t = ((4 * st.frame - i * span) << 16) / span;
        auto mix = [t](int32_t a, int32_t b) { return a + mulq(b - a, t, 16); };
        for (int k = 0; k < 2; k++) q[j][k] = mix(st.pros[i][k], st.pros[i + 1][k]);
        for (int k = 0; k < 28; k++) q[j][k + 2] = mix(st.points[i][k], st.points[i + 1][k]);
        for (int k = 0; k < 48; k++) s[k] += mix(st.points[i][k + 28], st.points[i + 1][k + 28]);
        for (int k = 0; k < 16; k++) avg[k] += q[j][14 + k];
        if (st.frame + 1 < st.duration[st.phone]) st.frame++;
        else if (st.phone + 1 < st.phones) { st.phone++; st.frame = 0; }
    }
    for (int k = 0; k < 48; k++) s[k] = mulq(s[k], st.sdQ[k], 26) + st.smQ[k];
    const Packed &x = pack(st, s, 48);
    const int32_t gain = toFixed(ldexpf(st.basisTop * log2e, 21 - x.bits), 16);
    for (int k = 0; k < 257; k++) st.env[g % 3][k] = scaled(dot(a34::basis + k * 48, x.q, 48), st.basisQ[k], gain);
    for (int j = 0; j < 4; j++)
        for (int k = 0; k < 30; k++)
            q[j][k] = mulq(q[j][k] - (k >= 14 ? avg[k - 14] >> 2 : 0), st.fdQ[k], 24) + st.fmQ[k];
}

static void control(State &st, int j, int n, Row &row) {
    int g = j / 4, b = j % 4;
    if (!b) {
        if (!g) group(st, 0);
        if ((g + 1) * 4 < n) group(st, g + 1);
    }
    const int32_t *q = st.fast[g % 2][b];
    const int hi = (n - 1) / 4;
    const int32_t *a = st.env[max(0, g - (b < 2)) % 3], *c = st.env[min(hi, g + (b >= 2)) % 3];
    const int t = b < 2 ? 5 + 2 * b : 2 * b - 3;
    row.hz = constrain(260.f * expf(.2f * constrain(ldexpf(q[0], -20), -4.f, 3.83f)), 50.f, 560.f);
    for (int k = 0; k < 12; k++) row.voiced[k] = sigmoid(st, q[k + 2]);
    constexpr int32_t low = int32_t(-13 * log2e * one), high = int32_t(7 * log2e * one);
    const Packed &x = pack(st, q + 14, 16);
    const int32_t gain = toFixed(ldexpf(st.expandTop * log2e, 21 - x.bits), 16);
    const int32_t energy = mulq(q[1], int32_t(1.45f * log2e * one), 20);
    int32_t peak = low;
    for (int k = 0; k < 257; k++) {
        const int32_t v = a[k] + ((c[k] - a[k]) * t >> 3) + st.baselineQ[k] + energy +
                          scaled(dot(a34::expand + 16 * k, x.q, 16), st.expandQ[k], gain);
        row.level[k] = constrain(v, low, high);
        peak = max(peak, row.level[k]);
    }
    row.peak = peak;
}

struct Turn {
    int32_t c, s;
    Turn(const int32_t *sn, int t) {
        t *= 2;
        if (t <= 128) { c = sn[128 - t]; s = -sn[t]; }
        else if (t <= 256) { c = -sn[t - 128]; s = -sn[256 - t]; }
        else { c = -sn[384 - t]; s = sn[t - 256]; }
    }
    [[gnu::always_inline]] int32_t re(int32_t x, int32_t y) const { return (mulh(x, c) - mulh(y, s)) * 2; }
    [[gnu::always_inline]] int32_t im(int32_t x, int32_t y) const { return (mulh(x, s) + mulh(y, c)) * 2; }
};

[[gnu::always_inline]] static inline void step(int32_t *p, int d, int32_t bx, int32_t by,
                                               int32_t cx, int32_t cy, int32_t dx, int32_t dy) {
    int32_t ax = p[0] + bx, ay = p[1] + by, ex = cx + dx, ey = cy + dy;
    bx = p[0] - bx; by = p[1] - by; cx -= dx; cy -= dy;
    p[0] = ax + ex; p[1] = ay + ey; p[2 * d] = bx + cy; p[2 * d + 1] = by - cx;
    p[4 * d] = ax - ex; p[4 * d + 1] = ay - ey; p[6 * d] = bx - cy; p[6 * d + 1] = by + cx;
}

static void transform(State &st) {
    for (int i = 1; i < 255; i++) {
        const int j = st.reversed[i];
        if (i < j) {
            std::swap(st.fft[2 * i], st.fft[2 * j]);
            std::swap(st.fft[2 * i + 1], st.fft[2 * j + 1]);
        }
    }
    for (int d = 1; d < 256; d *= 4) {
        for (int i = 0; i < 512; i += 8 * d) {
            int32_t *const p = st.fft + i;
            step(p, d, p[2 * d], p[2 * d + 1], p[4 * d], p[4 * d + 1], p[6 * d], p[6 * d + 1]);
        }
        for (int j = 1; j < d; j++) {
            const int t = j * (64 / d);
            const Turn u(st.sn, t), v(st.sn, 2 * t), z(st.sn, 3 * t);
            for (int i = 2 * j; i < 512; i += 8 * d) {
                int32_t *const p = st.fft + i;
                const int32_t bx = p[2 * d], by = p[2 * d + 1], cx = p[4 * d], cy = p[4 * d + 1], dx = p[6 * d], dy = p[6 * d + 1];
                step(p, d, v.re(bx, by), v.im(bx, by), u.re(cx, cy), u.im(cx, cy), z.re(dx, dy), z.im(dx, dy));
            }
        }
    }
}

static void forwardWind(State &st) {
    memcpy(st.fft, st.wind, sizeof(st.wind));
    transform(st);
    int32_t a = st.fft[0], b = st.fft[1];
    st.fft[0] = a + b; st.fft[512] = a - b; st.fft[1] = st.fft[513] = 0;
    for (int k = 1; k <= 128; k++) {
        int32_t *p = st.fft + 2 * k, *q = st.fft + 512 - 2 * k;
        int32_t sr = p[0] + q[0], si = p[1] - q[1], dr = p[0] - q[0], di = p[1] + q[1];
        int32_t c = st.sn[128 - k], s = st.sn[k];
        int32_t r = (mulh(c, di) - mulh(s, dr)) * 2, i = -(mulh(c, dr) + mulh(s, di)) * 2;
        p[0] = (sr + r) >> 1; p[1] = (si + i) >> 1;
        q[0] = (sr - r) >> 1; q[1] = (i - si) >> 1;
    }
}

static void backward(State &st) {
    int32_t a = st.fft[0], b = st.fft[512];
    st.fft[0] = a + b; st.fft[1] = b - a;
    for (int k = 1; k <= 128; k++) {
        int32_t *p = st.fft + 2 * k, *q = st.fft + 512 - 2 * k;
        int32_t sr = p[0] + q[0], si = p[1] - q[1], dr = p[0] - q[0], di = p[1] + q[1];
        int32_t c = st.sn[128 - k], s = st.sn[k];
        int32_t r = -(mulh(s, dr) + mulh(c, di)) * 2, i = (mulh(c, dr) - mulh(s, di)) * 2;
        p[0] = sr + r; p[1] = -si - i; q[0] = sr - r; q[1] = si - i;
    }
    transform(st);
    for (int j = 1; j < 512; j += 2) st.fft[j] = -st.fft[j];
}

struct Scale {
    int32_t m;
    int r;
    explicit Scale(float x) {
        int e;
        m = toFixed(frexpf(x, &e), 31);
        r = max(-31, min(31, -1 - e));
    }
    [[gnu::always_inline]] int32_t operator()(int32_t x) const {
        x = mulh(x, m);
        return r >= 0 ? x >> r : int32_t(uint32_t(x) << -r);
    }
};

static bool synth(State &st, int frames, koyori::Sink sink, koyori::Controls opts) {
    memset(st.acc, 0, sizeof(st.acc));
    double phase = .5;
    uint32_t rng = 2081;
    auto noise = [&]() { rng = 1664525u * rng + 1013904223u; return (int32_t)rng >> 13; };
    for (int i = 0; i < 512; i++) st.wind[i] = noise();
    for (int j = 0; j < frames + 2; j++) {
        if (j < frames) {
            control(st, j, frames, st.row);
            const float hz = st.row.hz * opts.pitch;
            uint32_t mixSum = 0, windSum = 0;
            for (int k = 0; k <= 256; k++) {
                const int m = st.ix[k];
                const int32_t amp = exp2Down(st, st.row.peak - st.row.level[k]);
                int32_t a = st.row.voiced[m] + mulh(st.row.voiced[m + 1] - st.row.voiced[m], st.w[k]) * 2;
                a = mulh(amp, a);
                st.mix[k] = a >> 6;
                st.g[k] = amp - a * 4;
                mixSum += st.mix[k];
                windSum += st.g[k] >> 8;
            }
            const float level = exp2f(st.row.peak / 1048576.f) * 45000.f * 256 * opts.gain / 512;
            const Scale pulse(min(ldexpf(level / sqrtf(hz), -20), ldexpf(2.f, 24) / (mixSum + 1.f)));
            const Scale wash(min(ldexpf(level / sqrtf(24000.f), -15), 46341.f / sqrtf(windSum + 1.f)));
            double old = phase;
            phase += double(hz) * 128 / 24000;
            for (int cycle = int(old) + 1; cycle <= int(phase); cycle++) {
                double pos = (cycle - old) * 24000 / hz;
                int shift = int(nearbyint(pos));
                float theta = tau * (shift - pos) / 512;
                int32_t c = toFixed(cosf(theta), 31), s = toFixed(sinf(theta), 31), r = 1 << 30, b = 0;
                for (int k = 0; k <= 256; k++) {
                    st.fft[2 * k] = mulh(st.mix[k], r);
                    st.fft[2 * k + 1] = mulh(st.mix[k], b);
                    int32_t t = (mulh(r, c) - mulh(b, s)) * 2;
                    b = (mulh(b, c) + mulh(r, s)) * 2;
                    r = t;
                }
                backward(st);
                for (int k = 0; k < 256; k++) {
                    st.acc[shift + k] += pulse(st.fft[k + 256]);
                    st.acc[shift + k + 256] += pulse(st.fft[k]);
                }
            }
            forwardWind(st);
            for (int k = 0; k <= 256; k++) {
                st.fft[2 * k] = mulh(st.fft[2 * k], st.g[k]);
                st.fft[2 * k + 1] = mulh(st.fft[2 * k + 1], st.g[k]);
            }
            backward(st);
            for (int k = 0; k < 256; k++) st.acc[128 + k] += wash(mulh(st.fft[128 + k], st.win[k]));
            memmove(st.wind, st.wind + 128, 384 * 4);
            for (int k = 384; k < 512; k++) st.wind[k] = noise();
        }
        if (j >= 2) {
            int16_t pcm[128];
            for (int k = 0; k < 128; k++) pcm[k] = int16_t(constrain((st.acc[k] + 128) >> 8, int32_t(-32767), int32_t(32767)));
            if (!sink(pcm, 128)) return false;
        }
        memmove(st.acc, st.acc + 128, 640 * 4);
        memset(st.acc + 640, 0, 512);
    }
    return true;
}

static bool run(koyori::Input e, koyori::Sink sink, koyori::Controls opts) {
    if (!sink || !e.x || e.n < 1 || e.n > Max) return false;
#ifdef ESP_PLATFORM
    auto *st = static_cast<State *>(heap_caps_aligned_alloc(16, sizeof(State), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!st) st = static_cast<State *>(heap_caps_aligned_alloc(16, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    auto *st = new State();
#endif
    if (!st) return false;
    initTables(*st);
    for (int i = 0; i < e.n; i++) {
        const float *r = e.x + i * 18;
        if (!(r[0] >= 0 && r[0] < 37 && r[0] == floorf(r[0]))) {
#ifdef ESP_PLATFORM
            heap_caps_free(st);
#else
            delete st;
#endif
            return false;
        }
        st->input[i][0] = r[0] == 0 ? 15 : (r[0] == 2 ? 33 : r[0]);
        for (int j = 1; j < 18; j++) {
            if (!std::isfinite(r[j])) {
#ifdef ESP_PLATFORM
                heap_caps_free(st);
#else
                delete st;
#endif
                return false;
            }
            st->input[i][j] = r[j];
        }
    }
    const int n = encode(*st, e.n, opts.speed);
    bool ok = n > 0 && synth(*st, n, sink, opts);
#ifdef ESP_PLATFORM
    heap_caps_free(st);
#else
    delete st;
#endif
    return ok;
}

}  // namespace koyori_fixed
