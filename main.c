/* Demo PS2: fisica 3D + piso flotante 200x200 (ps2sdk + gsKit) */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <audsrv.h>
#include <sbv_patches.h>
#include <iopheap.h>
#include <stdlib.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <math.h>
#include <time.h>
#include "model.h"

extern unsigned char audsrv_irx[];
extern unsigned int size_audsrv_irx;

#define SW 640.0f
#define SH 448.0f
#define FOCAL_X 480.0f
#define FOCAL_Y 448.0f          /* corrige el aspecto 4:3 */
#define NEARZ 0.5f
#define HALF 35.0f              /* piso de 70x70 */
#define CHUNK 2                 /* baldosas por lado de cada chunk (10x10 unidades) */
#define TILE 5.0f
#define VIEW 80.0f              /* distancia de dibujo de baldosas */
#define DT (1.0f / 60.0f)
#define RATE 22050

typedef struct { float x, y, z; } V3;
typedef struct { V3 p, v; int ground; float yaw, walk, swing, amp;
                 float sprint, crouch, aim, lean, fwdLean, squash, slideT; } Player;

static GSGLOBAL *gs;
static char padBuf[256] __attribute__((aligned(64)));
static Player pl;
static V3 cam;
static float cyaw, cpitch = 0.15f, sy_, cy_, sp_, cp_;
static float cool, recoil, flash;
static GSTEXTURE skin;
static unsigned int skinMem[128 * 128] __attribute__((aligned(128)));
static struct { V3 p; float t; } mark[32];
static int nmark;
enum { CAM_3P, CAM_1P, CAM_FREE };   /* Select cicla entre estos modos */
static int camMode;
static V3 fcam;
static int firing;
static int aimWant;

/* ---------- sonido: se sintetiza al arrancar ---------- */
static short sShot[RATE * 7 / 10], sPump[RATE / 4], sStep[RATE / 12], sJump[RATE / 6];
typedef struct { const short *d; int len, pos; } Voice;
static Voice voice[4];
static int audioOk;

static void play(int ch, const short *d, int len)
{
    voice[ch].d = d; voice[ch].len = len; voice[ch].pos = 0;
}
#define PLAY(ch, s) play(ch, s, sizeof(s) / 2)

static float noise(void) { return (rand() % 2001 - 1000) / 1000.0f; }

static void makeSounds(void)
{
    int i, n;
    float lp = 0, t;
    for (i = 0, n = sizeof(sShot) / 2; i < n; i++) {
        t = (float)i / RATE;
        lp += (noise() - lp) * 0.35f;
        sShot[i] = (short)(15000 * (lp * expf(-t * 9) + noise() * 0.6f * expf(-t * 40)
                   + 0.8f * sinf(6.283f * 60 * t) * expf(-t * 12)) * 0.8f);
    }
    for (i = 0, n = sizeof(sPump) / 2; i < n; i++) {   /* dos clics */
        t = (float)i / RATE;
        float e = expf(-t * 70) + (t > 0.13f ? expf(-(t - 0.13f) * 70) : 0);
        sPump[i] = (short)(9000 * noise() * e);
    }
    for (i = 0, n = sizeof(sStep) / 2, lp = 0; i < n; i++) {
        lp += (noise() - lp) * 0.08f;
        sStep[i] = (short)(14000 * lp * expf(-(float)i / RATE * 45));
    }
    for (i = 0, n = sizeof(sJump) / 2; i < n; i++) {
        t = (float)i / RATE;
        sJump[i] = (short)(6000 * sinf(6.283f * (160 + 500 * t) * t) * (1 - (float)i / n));
    }
}

static void audioInit(void)
{
    struct audsrv_fmt_t fmt;
    int ret = 0;
    SifInitIopHeap();
    SifLoadFileInit();
    sbv_patch_enable_lmb();
    SifLoadModule("rom0:LIBSD", 0, NULL);
    SifExecModuleBuffer(audsrv_irx, size_audsrv_irx, 0, NULL, &ret);
    if (audsrv_init() != 0) return;
    fmt.freq = RATE; fmt.bits = 16; fmt.channels = 1;
    audsrv_set_format(&fmt);
    audsrv_set_volume(MAX_VOLUME);
    audioOk = 1;
}

static void audioMix(void)
{
    static short out[512];
    int i, c;
    if (!audioOk) return;
    while (audsrv_queued() < 3072 && audsrv_available() >= (int)sizeof(out)) {
        for (i = 0; i < 512; i++) {
            int m = 0;
            for (c = 0; c < 4; c++)
                if (voice[c].d && voice[c].pos < voice[c].len)
                    m += voice[c].d[voice[c].pos++];
            out[i] = m > 32767 ? 32767 : m < -32768 ? -32768 : m;
        }
        audsrv_play_audio((char *)out, sizeof(out));
    }
}

/* ---------- 3D ---------- */
static V3 toView(V3 w)
{
    float x = w.x - cam.x, y = w.y - cam.y, z = w.z - cam.z;
    float x1 = x * cy_ - z * sy_;
    float z1 = x * sy_ + z * cy_;
    V3 o = { x1, y * cp_ + z1 * sp_, z1 * cp_ - y * sp_ };
    return o;
}

/* distancia con signo a cada plano del frustum */
static float planeDist(V3 v, int i)
{
    switch (i) {
    case 0:  return v.z - NEARZ;
    case 1:  return v.z * (SW * 0.5f / FOCAL_X) + v.x;
    case 2:  return v.z * (SW * 0.5f / FOCAL_X) - v.x;
    case 3:  return v.z * (SH * 0.5f / FOCAL_Y) + v.y;
    default: return v.z * (SH * 0.5f / FOCAL_Y) - v.y;
    }
}

static void quad3d(V3 a, V3 b, V3 c, V3 d, u64 col)
{
    V3 buf[2][12];
    float px[12], py[12];
    int pz[12], n = 4, cur = 0, i, k;

    buf[0][0] = toView(a); buf[0][1] = toView(b);
    buf[0][2] = toView(c); buf[0][3] = toView(d);

    for (k = 0; k < 5; k++) {           /* recorte Sutherland-Hodgman */
        int m = 0;
        for (i = 0; i < n; i++) {
            V3 p = buf[cur][i], q = buf[cur][(i + 1) % n];
            float dp = planeDist(p, k), dq = planeDist(q, k);
            if (dp >= 0) buf[!cur][m++] = p;
            if ((dp >= 0) != (dq >= 0)) {
                float t = dp / (dp - dq);
                V3 r = { p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t,
                         p.z + (q.z - p.z) * t };
                buf[!cur][m++] = r;
            }
        }
        cur = !cur;
        n = m;
        if (n < 3) return;
    }
    for (i = 0; i < n; i++) {
        float iz = 1.0f / buf[cur][i].z;
        px[i] = SW * 0.5f + buf[cur][i].x * FOCAL_X * iz;
        py[i] = SH * 0.5f - buf[cur][i].y * FOCAL_Y * iz;
        pz[i] = (int)(NEARZ * iz * 16000000.0f);
    }
    for (i = 1; i < n - 1; i++)
        gsKit_prim_triangle_3d(gs, px[0], py[0], pz[0], px[i], py[i], pz[i],
                               px[i+1], py[i+1], pz[i+1], col);
}

static u64 rgb(int r, int g, int b) { return GS_SETREG_RGBAQ(r, g, b, 0x80, 0x00); }

/* caja alineada a los ejes, solo caras visibles */
static void box(float x0, float y0, float z0, float x1, float y1, float z1,
                int r, int g, int b, int top)
{
    V3 A = {x0,y0,z0}, B = {x1,y0,z0}, C = {x1,y0,z1}, D = {x0,y0,z1};
    V3 E = {x0,y1,z0}, F = {x1,y1,z0}, G = {x1,y1,z1}, H = {x0,y1,z1};
    if (top && cam.y > y1) quad3d(E, F, G, H, rgb(r, g, b));
    if (cam.y < y0) quad3d(A, B, C, D, rgb(r/4, g/4, b/4));
    if (cam.z < z0) quad3d(A, B, F, E, rgb(r*3/4, g*3/4, b*3/4));
    if (cam.z > z1) quad3d(D, C, G, H, rgb(r*3/4, g*3/4, b*3/4));
    if (cam.x < x0) quad3d(A, D, H, E, rgb(r/2, g/2, b/2));
    if (cam.x > x1) quad3d(B, C, G, F, rgb(r/2, g/2, b/2));
}

/* un chunk entero queda fuera si sus 4 esquinas estan fuera del mismo plano del frustum */
static int chunkVisible(float x0, float z0, float sz)
{
    V3 c[4], v[4];
    int i, k;
    c[0].x = x0;      c[0].y = 0; c[0].z = z0;
    c[1].x = x0 + sz; c[1].y = 0; c[1].z = z0;
    c[2].x = x0 + sz; c[2].y = 0; c[2].z = z0 + sz;
    c[3].x = x0;      c[3].y = 0; c[3].z = z0 + sz;
    for (k = 0; k < 4; k++) v[k] = toView(c[k]);
    for (i = 0; i < 5; i++) {
        int allOut = 1;
        for (k = 0; k < 4; k++)
            if (planeDist(v[k], i) >= 0) { allOut = 0; break; }
        if (allOut) return 0;
    }
    return 1;
}

static void drawFloor(void)
{
    int i, j, ci, cj;
    int n = (int)(2 * HALF / TILE);          /* baldosas por lado: 14 */
    int nc = n / CHUNK;                      /* chunks por lado: 7 */
    float cw = CHUNK * TILE;
    box(-HALF, -4, -HALF, HALF, 0, HALF, 110, 80, 45, 0);   /* costados */
    if (cam.y <= 0) return;
    for (ci = 0; ci < nc; ci++) {
        float x0 = -HALF + ci * cw;
        if (fabsf(x0 + cw * 0.5f - cam.x) > VIEW + cw) continue;
        for (cj = 0; cj < nc; cj++) {
            float z0 = -HALF + cj * cw;
            if (fabsf(z0 + cw * 0.5f - cam.z) > VIEW + cw) continue;
            if (!chunkVisible(x0, z0, cw)) continue;
            for (i = ci * CHUNK; i < ci * CHUNK + CHUNK; i++) {
                float x = -HALF + i * TILE;
                for (j = cj * CHUNK; j < cj * CHUNK + CHUNK; j++) {
                    float z = -HALF + j * TILE;
                    float dz = z + TILE * 0.5f - cam.z, dx = x + TILE * 0.5f - cam.x;
                    V3 a = {x, 0, z}, b = {x + TILE, 0, z};
                    V3 c = {x + TILE, 0, z + TILE}, d = {x, 0, z + TILE};
                    if (dx * dx + dz * dz > VIEW * VIEW) continue;
                    quad3d(a, b, c, d, ((i + j) & 1) ? rgb(40, 170, 60) : rgb(25, 120, 45));
                }
            }
        }
    }
}

/* ---------- jugador ---------- */
static void reset(void)
{
    Player n = { {0, 0, 0}, {0, 0, 0}, 1, 0, 0, 0 };
    pl = n;
    nmark = 0;
}

static void physics(void)
{
    float old = pl.p.y, speed, vyPrev = pl.v.y;
    int step, wasGround = pl.ground;
    pl.v.y -= 20.0f * DT;
    pl.p.x += pl.v.x * DT;
    pl.p.y += pl.v.y * DT;
    pl.p.z += pl.v.z * DT;
    pl.ground = 0;
    if (fabsf(pl.p.x) < HALF && fabsf(pl.p.z) < HALF && pl.p.y <= 0 && old >= -0.3f) {
        pl.p.y = 0;
        pl.v.y = 0;
        pl.ground = 1;
    }
    if (!wasGround && pl.ground && vyPrev < -3.0f) pl.squash = -0.10f;  /* aterrizaje */
    pl.squash += (0.0f - pl.squash) * fminf(1.0f, 10.0f * DT);
    if (pl.p.y < -40) reset();

    speed = sqrtf(pl.v.x * pl.v.x + pl.v.z * pl.v.z);
    {
        float amp = speed / 4.5f, tgt;
        if (amp > 1.0f) amp = 1.0f;
        if (pl.ground && speed > 0.3f) {
            step = (int)(pl.walk / 3.1416f);
            pl.walk += speed * 1.8f * DT;
            if ((int)(pl.walk / 3.1416f) != step) PLAY(2, sStep);
        } else
            amp = 0.0f;
        pl.amp += (amp - pl.amp) * fminf(1.0f, 8.0f * DT);
        tgt = pl.ground ? sinf(pl.walk) * 0.55f * pl.amp : -0.25f;
        pl.swing += (tgt - pl.swing) * fminf(1.0f, 14.0f * DT);
    }
    {   /* se apoya hacia el lado al girar, se inclina al correr, apunta suave */
        float cy = cosf(pl.yaw), sy2 = sinf(pl.yaw), side = (pl.v.x * cy - pl.v.z * sy2) / 6.0f;
        if (side > 1.0f) side = 1.0f;
        if (side < -1.0f) side = -1.0f;
        pl.lean += (side * 0.10f - pl.lean) * fminf(1.0f, 8.0f * DT);
        pl.fwdLean += (pl.sprint * 0.16f - pl.aim * 0.05f - pl.fwdLean) * fminf(1.0f, 6.0f * DT);
        pl.aim += ((aimWant ? 1.0f : 0.0f) - pl.aim) * fminf(1.0f, 12.0f * DT);
    }
    if (pl.slideT > 0) pl.slideT -= DT;

    if (cool > 0) {
        float before = cool;
        cool -= DT;
        if (before > 0.55f && cool <= 0.55f) PLAY(1, sPump);
    }
    recoil *= 0.88f;
    if (flash > 0) flash -= DT;
    for (step = 0; step < 32; step++)
        if (mark[step].t > 0) mark[step].t -= DT;
}

/* el cuerpo gira hacia donde camina; al apuntar o en 1a persona sigue a la camara */
static void bodyTurn(void)
{
    float tgt = pl.yaw, d, spd = sqrtf(pl.v.x * pl.v.x + pl.v.z * pl.v.z);
    if (camMode == CAM_1P || firing || cool > 0) tgt = cyaw;
    else if (spd > 0.5f) tgt = atan2f(pl.v.x, pl.v.z);
    d = tgt - pl.yaw;
    while (d > 3.1416f) d -= 6.2832f;
    while (d < -3.1416f) d += 6.2832f;
    pl.yaw += d * fminf(1.0f, 10.0f * DT);
}

static void shoot(void)
{
    int i;
    float cpi = cosf(cpitch), spi = sinf(cpitch);
    cool = 0.9f; recoil = 1.0f; flash = 0.06f;
    PLAY(0, sShot);
    for (i = 0; i < 8; i++) {             /* perdigones contra el piso */
        float yaw = cyaw + noise() * 0.05f;
        float dy = -spi + noise() * 0.05f;
        V3 o = cam;                  /* sale de la camara: el disparo va a la mira */
        float t;
        if (dy >= -0.01f || o.y <= 0) continue;
        t = o.y / -dy;
        mark[nmark].p.x = o.x + sinf(yaw) * cpi * t;
        mark[nmark].p.z = o.z + cosf(yaw) * cpi * t;
        mark[nmark].p.y = 0.02f;
        mark[nmark].t = 5.0f;
        if (fabsf(mark[nmark].p.x) > HALF || fabsf(mark[nmark].p.z) > HALF)
            mark[nmark].t = 0;
        nmark = (nmark + 1) % 32;
    }
}

/* ---------- dibujo del personaje ---------- */
static V3 local(V3 o)                     /* modelo -> mundo */
{
    float s = sinf(pl.yaw), c = cosf(pl.yaw);
    V3 w = { pl.p.x + o.x * c + o.z * s, pl.p.y + o.y, pl.p.z - o.x * s + o.z * c };
    return w;
}

static void drawPlayer(void)
{
    int i, k;
    float bob = 0.03f * pl.amp * fabsf(sinf(pl.walk));
    float up = bob - 0.15f * pl.crouch + pl.squash;     /* altura de torso y brazos */
    for (i = 0; i < NTRIS; i++) {
        const Tri *t = &model[i];
        float px[3], py[3], a = 0, sa, ca, l, kn = 0;
        int pz[3], sh;
        if (t->part == 1) {
            a = pl.swing - 0.45f * pl.crouch;
            kn = 0.9f * pl.amp * fmaxf(0.0f, -cosf(pl.walk)) + 1.1f * pl.crouch;
        }
        if (t->part == 2) {
            a = -pl.swing - 0.45f * pl.crouch;
            kn = 0.9f * pl.amp * fmaxf(0.0f, cosf(pl.walk)) + 1.1f * pl.crouch;
        }
        sa = sinf(a); ca = cosf(a);
        for (k = 0; k < 3; k++) {
            V3 o = { t->p[k][0], t->p[k][1], t->p[k][2] }, v;
            if (kn > 0 && (t->part == 1 || t->part == 2)) {      /* rodilla */
                float w = (0.60f - o.y) / 0.12f, kk, ks, kc, y, z;
                if (w > 0) {
                    kk = fminf(w, 1.0f) * kn; ks = sinf(kk); kc = cosf(kk);
                    y = o.y - 0.54f; z = o.z;
                    o.y = 0.54f + y * kc - z * ks;
                    o.z = y * ks + z * kc;
                }
            }
            if (a != 0) {                                       /* cadera */
                float y = o.y - 0.95f, z = o.z;
                o.y = 0.95f + y * ca - z * sa;
                o.z = y * sa + z * ca;
            }
            if (t->part == 3) {                  /* brazos: balanceo opuesto + postura de apuntar */
                float aa = (o.x < 0 ? -1.0f : 1.0f) * 0.3f * (1.0f + 0.5f * pl.sprint) * pl.amp * sinf(pl.walk)
                           - 1.25f * pl.aim;
                float sa2 = sinf(aa), ca2 = cosf(aa), y = o.y - 1.43f, z = o.z;
                o.y = 1.43f + y * ca2 - z * sa2;
                o.z = y * sa2 + z * ca2;
            }
            if (t->part == 0 || t->part >= 3) {  /* torso, brazos y arma: inclinacion + altura */
                float y = o.y - 0.95f, z = o.z, x = o.x;
                float cf = cosf(pl.fwdLean), sf = sinf(pl.fwdLean);
                float cl = cosf(pl.lean), sl = sinf(pl.lean);
                float y1 = y * cf - z * sf;
                o.x = x * cl + y1 * sl;
                o.y = 0.95f + y1 * cl - x * sl + up;
                o.z = y * sf + z * cf;
            }
            if (t->part >= 3) { o.z -= recoil * 0.12f; o.y += recoil * 0.05f; }
            if (t->part == 5 && cool > 0.25f && cool < 0.55f)
                o.z -= 0.12f * sinf((cool - 0.25f) / 0.3f * 3.1416f);
            v = toView(local(o));
            if (v.z < NEARZ) break;
            l = 1.0f / v.z;
            px[k] = SW * 0.5f + v.x * FOCAL_X * l;
            py[k] = SH * 0.5f - v.y * FOCAL_Y * l;
            pz[k] = (int)(NEARZ * l * 16000000.0f);
        }
        if (k < 3) continue;
        l = fabsf(t->n[1] * 0.7f + (t->n[0] * cosf(pl.yaw) + t->n[2] * sinf(pl.yaw)) * 0.5f);
        sh = 70 + (int)(l * 70);
        if (sh > 128) sh = 128;
        gsKit_prim_triangle_texture_3d(gs, &skin,
            px[0], py[0], pz[0], t->uv[0][0], t->uv[0][1],
            px[1], py[1], pz[1], t->uv[1][0], t->uv[1][1],
            px[2], py[2], pz[2], t->uv[2][0], t->uv[2][1], rgb(sh, sh, sh));
    }
}

static void flat(V3 p, float r, u64 col)
{
    V3 a = {p.x - r, p.y, p.z - r}, b = {p.x + r, p.y, p.z - r};
    V3 c = {p.x + r, p.y, p.z + r}, d = {p.x - r, p.y, p.z + r};
    quad3d(a, b, c, d, col);
}

static void effects(void)
{
    int i;
    for (i = 0; i < 32; i++)
        if (mark[i].t > 0) flat(mark[i].p, 0.09f, rgb(25, 20, 15));
    if (flash > 0) {
        V3 m = {0.16f, 1.22f, 1.08f}, f = {0.16f, 1.22f, 1.55f};
        V3 u = {0.16f, 1.40f, 1.25f}, d = {0.16f, 1.04f, 1.25f};
        V3 l = {0.0f, 1.22f, 1.25f}, r = {0.32f, 1.22f, 1.25f};
        quad3d(local(m), local(u), local(f), local(d), rgb(255, 210, 60));
        quad3d(local(m), local(l), local(f), local(r), rgb(255, 160, 30));
    }
}

/* ---------- entrada ---------- */
static float axis(u8 v)
{
    float f = ((int)v - 128) / 128.0f;
    return fabsf(f) < 0.25f ? 0.0f : f;
}

static void input(void)
{
    static u16 old = 0;
    static int analog = 0;
    struct padButtonStatus st;
    Player *p = &pl;
    float mx = 0, mz = 0, up = 0, sprintT = 0, crouchT = 0;
    u16 now, hit;
    int state = padGetState(0, 0);

    firing = 0;
    aimWant = 0;
    if (state != PAD_STATE_STABLE && state != PAD_STATE_FINDCTP1) return;
    if (!analog) {
        padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
        analog = 1;
        return;
    }
    if (!padRead(0, 0, &st)) return;
    now = 0xffff ^ st.btns;
    hit = now & ~old;
    old = now;

    if (hit & PAD_SELECT) {               /* Select: 3a persona -> 1a persona -> camara libre */
        camMode = (camMode + 1) % 3;
        fcam = cam;
    }
    if ((st.mode >> 4) == 7 || (st.mode >> 4) == 5) {
        mx = axis(st.ljoy_h);
        mz = -axis(st.ljoy_v);
        cyaw   += axis(st.rjoy_h) * 2.5f * DT;
        cpitch += axis(st.rjoy_v) * 1.5f * DT;
    }
    if (now & PAD_LEFT)  mx = -1;
    if (now & PAD_RIGHT) mx = 1;
    if (now & PAD_UP)    mz = 1;
    if (now & PAD_DOWN)  mz = -1;
    if (now & PAD_L1) cyaw -= 2.0f * DT;
    if (now & PAD_R1) cyaw += 2.0f * DT;
    {
        float lo = camMode == CAM_1P ? -1.2f : -0.25f;
        if (cpitch < lo) cpitch = lo;
        if (cpitch > 1.35f) cpitch = 1.35f;
    }

    if (camMode == CAM_FREE) {            /* camara libre: el personaje queda quieto */
        float s = sinf(cyaw), c = cosf(cyaw), v = 12.0f * DT;
        up = ((now & PAD_R2) ? 1.0f : 0.0f) - ((now & PAD_L2) ? 1.0f : 0.0f);
        fcam.x += (mx * c + mz * s) * v;
        fcam.z += (mz * c - mx * s) * v;
        fcam.y += up * 8.0f * DT;
        p->v.x *= 0.8f; p->v.z *= 0.8f;
    } else {
        float s = sinf(cyaw), c = cosf(cyaw), vmax, tx, tz, k;
        int moving = (mx != 0 || mz != 0);
        int sprinting = (now & PAD_L3) && mz > 0.5f && p->ground && !(now & PAD_CIRCLE);
        int crouching = (now & PAD_CIRCLE) && p->ground;

        if ((hit & PAD_CIRCLE) && p->ground && pl.sprint > 0.6f && pl.slideT <= 0)
            pl.slideT = 0.7f;             /* correr + circulo = deslizarse */
        if (pl.slideT > 0) {
            p->v.x *= 0.985f; p->v.z *= 0.985f;
            crouchT = 1;
        } else {
            vmax = crouching ? 2.2f : sprinting ? 8.0f : 5.0f;
            tx = (mx * c + mz * s) * vmax;
            tz = (mz * c - mx * s) * vmax;
            k = p->ground ? (moving ? 0.2f : 0.4f) : 0.03f;
            p->v.x += (tx - p->v.x) * k;
            p->v.z += (tz - p->v.z) * k;
            if ((hit & PAD_CROSS) && p->ground) { p->v.y = 7.0f; PLAY(3, sJump); }
            crouchT = crouching ? 1.0f : 0.0f;
            sprintT = sprinting ? 1.0f : 0.0f;
            firing = ((now & (PAD_R2 | PAD_SQUARE)) != 0) && !sprinting;
            aimWant = (((now & PAD_L2) != 0) || firing) && !sprinting;
            if (firing && cool <= 0) shoot();
        }
    }
    pl.sprint += (sprintT - pl.sprint) * fminf(1.0f, 6.0f * DT);
    pl.crouch += (crouchT - pl.crouch) * fminf(1.0f, 10.0f * DT);
    if (hit & PAD_TRIANGLE) reset();
}

/* ---------- HUD: letras propias, no depende de fuentes ---------- */
static void hud(int fps)
{
    static const u8 font[13][5] = {   /* 3x5: 0-9, F, P, S */
        {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
        {7,4,7,1,7},{7,4,7,5,7},{7,1,1,1,1},{7,5,7,5,7},{7,5,7,1,7},
        {7,4,6,4,4},{7,5,7,4,4},{7,4,7,1,7}
    };
    int txt[7] = {10, 11, 12, -1, fps / 100 % 10, fps / 10 % 10, fps % 10};
    int i, x, y;
    for (i = 0; i < 7; i++) {
        if (txt[i] < 0) continue;
        for (y = 0; y < 5; y++)
            for (x = 0; x < 3; x++)
                if (font[txt[i]][y] & (4 >> x)) {
                    float px = 32 + i * 16 + x * 4, py = 28 + y * 4;
                    gsKit_prim_sprite(gs, px, py, px + 4, py + 4, 0xFFFFFF,
                                      rgb(255, 255, 255));
                }
    }
}

int main(void)
{
    int i, frames = 0, fps = 0;
    clock_t last;

    SifInitRpc(0);
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    padInit(0);
    padPortOpen(0, 0, padBuf);
    makeSounds();
    audioInit();

    gs = gsKit_init_global_custom(2 * 1024 * 1024, 256 * 1024);
    gs->Mode = GS_MODE_NTSC;             /* 60 Hz */
    gs->Interlace = GS_INTERLACED;
    gs->Field = GS_FIELD;
    gs->Width = 640;
    gs->Height = 448;
    gs->PSM = GS_PSM_CT24;
    gs->PSMZ = GS_PSMZ_24;
    gs->DoubleBuffering = GS_SETTING_ON;
    gs->ZBuffering = GS_SETTING_ON;

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gs);
    for (i = 0; i < 128 * 128; i++)
        skinMem[i] = skin_rgb[i*3] | (skin_rgb[i*3+1] << 8) |
                     (skin_rgb[i*3+2] << 16) | 0x80000000u;
    skin.Width = skin.Height = 128;
    skin.PSM = GS_PSM_CT32;
    skin.Filter = GS_FILTER_LINEAR;
    skin.Mem = (void *)skinMem;
    skin.Vram = gsKit_vram_alloc(gs, gsKit_texture_size(128, 128, GS_PSM_CT32),
                                 GSKIT_ALLOC_USERBUFFER);
    gsKit_texture_upload(gs, &skin);
    gsKit_mode_switch(gs, GS_ONESHOT);

    reset();
    last = clock();

    while (1) {
        input();
        physics();
        bodyTurn();

        sy_ = sinf(cyaw);   cy_ = cosf(cyaw);
        sp_ = sinf(cpitch); cp_ = cosf(cpitch);
        if (camMode == CAM_FREE) {
            cam = fcam;
        } else if (camMode == CAM_1P) {     /* ojos del personaje */
            cam.x = pl.p.x; cam.y = pl.p.y + 1.6f; cam.z = pl.p.z;
        } else {                            /* 3a persona, orbita alrededor del personaje */
            cam.x = pl.p.x - sy_ * cp_ * 4.5f + cy_ * 0.8f;
            cam.y = pl.p.y + 1.6f + sp_ * 4.5f;
            cam.z = pl.p.z - cy_ * cp_ * 4.5f - sy_ * 0.8f;
        }
        audioMix();

        gsKit_clear(gs, rgb(90, 160, 230));
        drawFloor();
        if (camMode != CAM_1P) drawPlayer();
        effects();
        {   /* mira */
            gsKit_prim_sprite(gs, 317, 223, 323, 225, 0xFFFFFF, rgb(255, 255, 255));
            gsKit_prim_sprite(gs, 319, 221, 321, 227, 0xFFFFFF, rgb(255, 255, 255));
        }
        hud(fps);

        gsKit_queue_exec(gs);
        gsKit_sync_flip(gs);

        frames++;
        if (clock() - last >= CLOCKS_PER_SEC) {
            fps = (int)((float)frames * CLOCKS_PER_SEC / (clock() - last) + 0.5f);
            frames = 0;
            last = clock();
        }
    }
    return 0;
}
