/* Demo PS2: fisica 3D + piso flotante 200x200 (ps2sdk + gsKit) */
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <math.h>
#include <time.h>

#define SW 640.0f
#define SH 448.0f
#define FOCAL_X 480.0f
#define FOCAL_Y 448.0f          /* corrige el aspecto 4:3 */
#define NEARZ 0.5f
#define HALF 100.0f             /* piso de 200x200 */
#define TILE 5.0f
#define VIEW 80.0f              /* distancia de dibujo de baldosas */
#define MAXB 32
#define DT (1.0f / 60.0f)

typedef struct { float x, y, z; } V3;
typedef struct { V3 p, v; float h; int r, g, b, ground; } Body;

static GSGLOBAL *gs;
static char padBuf[256] __attribute__((aligned(64)));
static Body body[MAXB];          /* body[0] = jugador */
static int nbody, nextBox = 1;
static V3 cam;
static float cyaw = 0.0f, cpitch = 0.35f, sy_, cy_, sp_, cp_;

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

static void drawFloor(void)
{
    int i, j, n = (int)(2 * HALF / TILE);
    box(-HALF, -4, -HALF, HALF, 0, HALF, 110, 80, 45, 0);   /* costados */
    if (cam.y <= 0) return;
    for (i = 0; i < n; i++) {
        float x = -HALF + i * TILE;
        if (fabsf(x + TILE * 0.5f - cam.x) > VIEW) continue;
        for (j = 0; j < n; j++) {
            float z = -HALF + j * TILE;
            float dz = z + TILE * 0.5f - cam.z, dx = x + TILE * 0.5f - cam.x;
            V3 a = {x, 0, z}, b = {x + TILE, 0, z};
            V3 c = {x + TILE, 0, z + TILE}, d = {x, 0, z + TILE};
            if (dx * dx + dz * dz > VIEW * VIEW) continue;
            quad3d(a, b, c, d, ((i + j) & 1) ? rgb(40, 170, 60) : rgb(25, 120, 45));
        }
    }
}

/* ---------- fisica ---------- */
static void setBody(int i, float x, float y, float z, float h, int r, int g, int b)
{
    Body n = { {x, y, z}, {0, 0, 0}, h, r, g, b, 0 };
    body[i] = n;
}

static void reset(void)
{
    int i;
    setBody(0, 0, 3, 0, 1.0f, 230, 60, 50);
    for (i = 1; i < 16; i++)
        setBody(i, ((i % 5) - 2) * 3.0f, 4 + i * 2.0f, 12 + (i / 5) * 3.0f,
                1.0f, 80 + i * 37 % 170, 80 + i * 71 % 170, 220);
    nbody = 16;
    nextBox = 1;
}

static void collide(Body *a, Body *b)
{
    float s = a->h + b->h;
    float dx = b->p.x - a->p.x, dy = b->p.y - a->p.y, dz = b->p.z - a->p.z;
    float ox = s - fabsf(dx), oy = s - fabsf(dy), oz = s - fabsf(dz);
    float *pa, *pb, *va, *vb, o, d, rel;

    if (ox <= 0 || oy <= 0 || oz <= 0) return;
    if (oy <= ox && oy <= oz) {
        o = oy; d = dy; pa = &a->p.y; pb = &b->p.y; va = &a->v.y; vb = &b->v.y;
        if (d > 0) b->ground = 1; else a->ground = 1;
    } else if (ox <= oz) {
        o = ox; d = dx; pa = &a->p.x; pb = &b->p.x; va = &a->v.x; vb = &b->v.x;
    } else {
        o = oz; d = dz; pa = &a->p.z; pb = &b->p.z; va = &a->v.z; vb = &b->v.z;
    }
    d = d < 0 ? -1.0f : 1.0f;
    *pa -= d * o * 0.5f;
    *pb += d * o * 0.5f;
    rel = (*vb - *va) * d;
    if (rel < 0) {                       /* choque con poco rebote */
        float imp = -rel * 0.6f;
        *va -= d * imp;
        *vb += d * imp;
    }
}

static void physics(void)
{
    int i, j, it;
    for (i = 0; i < nbody; i++) {
        Body *b = &body[i];
        float oldBottom = b->p.y - b->h;
        b->ground = 0;
        b->v.y -= 25.0f * DT;
        b->p.x += b->v.x * DT;
        b->p.y += b->v.y * DT;
        b->p.z += b->v.z * DT;
        if (fabsf(b->p.x) < HALF + b->h && fabsf(b->p.z) < HALF + b->h &&
            b->p.y - b->h < 0 && oldBottom >= -0.5f) {
            b->p.y = b->h;
            b->v.y = b->v.y < -3.0f ? -b->v.y * 0.35f : 0;
            b->v.x *= 0.96f;
            b->v.z *= 0.96f;
            b->ground = 1;
        }
        if (b->p.y < -60)                /* se cayo: reaparece */
            setBody(i, 0, 20, 0, b->h, b->r, b->g, b->b);
    }
    for (it = 0; it < 3; it++)
        for (i = 0; i < nbody; i++)
            for (j = i + 1; j < nbody; j++)
                collide(&body[i], &body[j]);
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
    Body *p = &body[0];
    float mx = 0, mz = 0;
    u16 now, hit;
    int state = padGetState(0, 0);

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
    if (cpitch < 0.05f) cpitch = 0.05f;
    if (cpitch > 1.2f)  cpitch = 1.2f;

    {   /* movimiento relativo a la camara */
        float s = sinf(cyaw), c = cosf(cyaw);
        float tx = (mx * c + mz * s) * 15.0f, tz = (mz * c - mx * s) * 15.0f;
        float k = p->ground ? 0.2f : 0.04f;
        p->v.x += (tx - p->v.x) * k;
        p->v.z += (tz - p->v.z) * k;
        if ((hit & PAD_CROSS) && p->ground) p->v.y = 13.0f;
        if (hit & PAD_SQUARE) {          /* lanzar caja */
            int i = nbody < MAXB ? nbody++ : nextBox;
            if (++nextBox >= MAXB) nextBox = 1;
            setBody(i, p->p.x + s * 3, p->p.y + 1.5f, p->p.z + c * 3,
                    1.0f, 240, 190, 40);
            body[i].v.x = s * 28;
            body[i].v.y = 8;
            body[i].v.z = c * 28;
        }
    }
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
    gsKit_mode_switch(gs, GS_ONESHOT);

    reset();
    last = clock();

    while (1) {
        input();
        physics();

        sy_ = sinf(cyaw);   cy_ = cosf(cyaw);
        sp_ = sinf(cpitch); cp_ = cosf(cpitch);
        cam.x = body[0].p.x - sy_ * cp_ * 16.0f;
        cam.y = body[0].p.y + sp_ * 16.0f + 1.0f;
        cam.z = body[0].p.z - cy_ * cp_ * 16.0f;

        gsKit_clear(gs, rgb(90, 160, 230));
        drawFloor();
        for (i = 0; i < nbody; i++) {
            Body *b = &body[i];
            box(b->p.x - b->h, b->p.y - b->h, b->p.z - b->h,
                b->p.x + b->h, b->p.y + b->h, b->p.z + b->h,
                b->r, b->g, b->b, 1);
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
