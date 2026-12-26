#include "game.h"
#include "rlgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char g_map[MAP_H][MAP_W + 1];
bool g_doorOpen[MAP_W][MAP_H];
char g_doorFloor[MAP_W][MAP_H];
static bool s_navBlocked[MAP_W][MAP_H];

typedef struct Quad {
    Vector3 p[4];
    Vector2 uv[4];
    Color c[4];
} Quad;

typedef struct Batch {
    int tex;
    Quad *q;
    int count;
    int cap;
    Mesh mesh;
    bool hasMesh;
} Batch;

static Batch s_batches[MAX_WORLD_BATCHES];
static int s_batchCount = 0;
static Material s_mat[TEX_COUNT];
static bool s_matInit = false;
static Mesh s_barrelMesh;
static bool s_barrelInit = false;

/* ------------------------------------------------------------------------- */
/* Map queries                                                               */
/* ------------------------------------------------------------------------- */
bool World_InBounds(int cx, int cy)
{
    return cx >= 0 && cy >= 0 && cx < MAP_W && cy < MAP_H;
}

char World_Cell(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return '#';
    return g_map[cy][cx];
}

bool World_IsFloorChar(char c)
{
    return c == '.' || c == ',' || c == '_' || c == 'w' || c == ';' || c == ':' || c == 'r';
}

bool World_IsWallChar(char c)
{
    return c == '#' || c == 'H' || c == 'B' || c == 'C' || c == 'K' || c == 'W' || c == 'D' || c == 'X' || c == 'S';
}

bool World_IsOutdoorCell(int cx, int cy)
{
    char c = World_Cell(cx, cy);
    return c == '.' || c == ',';
}

bool World_CellBlocks(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return true;
    return !World_IsFloorChar(g_map[cy][cx]);
}

bool World_NavBlocked(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return true;
    return s_navBlocked[cx][cy];
}

int World_FloorTexChar(char c)
{
    switch (c) {
        case '.': return TEX_FLOOR_COBBLE;
        case ',': return TEX_FLOOR_FLAG;
        case '_': return TEX_FLOOR_WOOD;
        case 'w': return TEX_FLOOR_WOOD_DARK;
        case ';': return TEX_FLOOR_TILE;
        case ':': return TEX_FLOOR_CRYPT;
        case 'r': return TEX_FLOOR_CARPET;
        default: return TEX_FLOOR_COBBLE;
    }
}

int World_CeilTexForFloor(char c)
{
    return (c == '_' || c == 'w') ? TEX_CEIL_WOOD : TEX_CEIL_STONE;
}

static int WallTexChar(char c)
{
    switch (c) {
        case '#': return TEX_WALL_STONE;
        case 'H': return TEX_WALL_STONE_ROUGH;
        case 'B': return TEX_WALL_BRICK;
        case 'C': return TEX_WALL_DARK;
        case 'K': return TEX_WALL_CURSED;
        case 'S': return TEX_WALL_SECRET;
        case 'W': return TEX_WALL_WINDOW;
        case 'D': return TEX_DOOR_WOOD;
        case 'X': return TEX_DOOR_GATE;
        default: return TEX_WALL_STONE;
    }
}

static char ChooseDoorFloor(int cx, int cy)
{
    /* Prefer indoor floors so doors inherit a ceiling; otherwise outdoor path. */
    static const int dx[4] = { 0, 1, 0, -1 };
    static const int dz[4] = { -1, 0, 1, 0 };
    for (int i = 0; i < 4; i++) {
        int nx = cx + dx[i], ny = cy + dz[i];
        char c = World_Cell(nx, ny);
        if (c == '_' || c == 'w' || c == ';' || c == ':' || c == 'r') {
            /* doors into the courtyard should use flagstone if both sides are doors */
            return c;
        }
    }
    for (int i = 0; i < 4; i++) {
        int nx = cx + dx[i], ny = cy + dz[i];
        char c = World_Cell(nx, ny);
        if (c == ',' || c == '.') return c;
    }
    return '_';
}

bool World_LoadMap(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        TraceLog(LOG_ERROR, "Cannot open map: %s", path);
        return false;
    }
    char line[256];
    int row = 0;
    while (row < MAP_H && fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len < (size_t)MAP_W) {
            while (len < (size_t)MAP_W) line[len++] = '#';
            line[len] = 0;
        }
        for (int x = 0; x < MAP_W; x++) g_map[row][x] = line[x];
        g_map[row][MAP_W] = 0;
        row++;
    }
    fclose(f);
    if (row != MAP_H) {
        TraceLog(LOG_ERROR, "Map has %d rows, expected %d", row, MAP_H);
        return false;
    }
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            g_doorOpen[x][y] = false;
            g_doorFloor[x][y] = 0;
            char c = g_map[y][x];
            if (c == 'D' || c == 'X' || c == 'S') g_doorFloor[x][y] = ChooseDoorFloor(x, y);
        }
    }
    World_RebuildNav();
    return true;
}

/* ------------------------------------------------------------------------- */
/* Navigation & collision                                                    */
/* ------------------------------------------------------------------------- */
void World_RebuildNav(void)
{
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            bool blocked = World_CellBlocks(x, y);
            if (!blocked) {
                float px = (x + 0.5f) * CELL;
                float pz = (y + 0.5f) * CELL;
                for (int i = 0; i < g_propCount && !blocked; i++) {
                    const Prop *p = &g_props[i];
                    if (!p->solid) continue;
                    if (p->round) {
                        float rr = p->size.x * 0.5f + 0.22f;
                        float dx = px - p->pos.x, dz = pz - p->pos.z;
                        if (dx * dx + dz * dz < rr * rr) blocked = true;
                    } else {
                        float hx = p->size.x * 0.5f + 0.22f, hz = p->size.z * 0.5f + 0.22f;
                        if (fabsf(px - p->pos.x) < hx && fabsf(pz - p->pos.z) < hz) blocked = true;
                    }
                }
            }
            s_navBlocked[x][y] = blocked;
        }
    }
}

bool World_BlockedAt(float x, float z, float radius)
{
    int cx0 = (int)floorf((x - radius) / CELL);
    int cx1 = (int)floorf((x + radius) / CELL);
    int cy0 = (int)floorf((z - radius) / CELL);
    int cy1 = (int)floorf((z + radius) / CELL);
    for (int cy = cy0; cy <= cy1; cy++) {
        for (int cx = cx0; cx <= cx1; cx++) {
            if (World_CellBlocks(cx, cy)) {
                float minx = cx * CELL, maxx = (cx + 1) * CELL;
                float minz = cy * CELL, maxz = (cy + 1) * CELL;
                float qx = x < minx ? minx : (x > maxx ? maxx : x);
                float qz = z < minz ? minz : (z > maxz ? maxz : z);
                float dx = x - qx, dz = z - qz;
                if (dx * dx + dz * dz < radius * radius) return true;
            }
        }
    }
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid) continue;
        if (p->round) {
            float rr = p->size.x * 0.5f + radius;
            float dx = x - p->pos.x, dz = z - p->pos.z;
            if (dx * dx + dz * dz < rr * rr) return true;
        } else {
            float minx = p->pos.x - p->size.x * 0.5f, maxx = p->pos.x + p->size.x * 0.5f;
            float minz = p->pos.z - p->size.z * 0.5f, maxz = p->pos.z + p->size.z * 0.5f;
            float qx = x < minx ? minx : (x > maxx ? maxx : x);
            float qz = z < minz ? minz : (z > maxz ? maxz : z);
            float dx = x - qx, dz = z - qz;
            if (dx * dx + dz * dz < radius * radius) return true;
        }
    }
    return false;
}

bool World_MoveActor(Vector3 *pos, float dx, float dz, float radius)
{
    bool moved = false;
    if (dx != 0.0f) {
        if (!World_BlockedAt(pos->x + dx, pos->z, radius)) { pos->x += dx; moved = true; }
    }
    if (dz != 0.0f) {
        if (!World_BlockedAt(pos->x, pos->z + dz, radius)) { pos->z += dz; moved = true; }
    }
    return moved;
}

bool World_PointIndoor(float x, float z)
{
    int cx = (int)floorf(x / CELL), cy = (int)floorf(z / CELL);
    return !World_IsOutdoorCell(cx, cy);
}

/* ------------------------------------------------------------------------- */
/* Opening doors / secret walls                                              */
/* ------------------------------------------------------------------------- */
void World_OpenArea(int cx, int cy)
{
    if (!World_InBounds(cx, cy)) return;
    char kind = g_map[cy][cx];
    if (kind != 'D' && kind != 'X' && kind != 'S') return;
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    static bool seen[MAP_W][MAP_H];
    memset(seen, 0, sizeof(seen));
    int head = 0, tail = 0;
    qx[tail] = cx; qy[tail] = cy; tail++;
    seen[cx][cy] = true;
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dz[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        int x = qx[head], y = qy[head]; head++;
        for (int i = 0; i < 4; i++) {
            int nx = x + dx[i], ny = y + dz[i];
            if (!World_InBounds(nx, ny) || seen[nx][ny]) continue;
            if (g_map[ny][nx] == kind) {
                seen[nx][ny] = true;
                qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    for (int i = 0; i < tail; i++) {
        int x = qx[i], y = qy[i];
        g_map[y][x] = g_doorFloor[x][y] ? g_doorFloor[x][y] : '_';
        g_doorOpen[x][y] = true;
    }
    World_RebuildNav();
    World_RebuildVisuals();
}

/* ------------------------------------------------------------------------- */
/* Ray casting                                                               */
/* ------------------------------------------------------------------------- */
/* Ray vs. solid props (crates, pillars, pews, barrels...) so that props block
 * bullets and line-of-sight just like walls do. */
static float RaycastProps(Vector3 o, Vector3 d, float maxDist)
{
    float best = maxDist;
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        if (!p->solid) continue;
        if (p->round) {
            float r = p->size.x * 0.5f;
            float ox = o.x - p->pos.x, oz = o.z - p->pos.z;
            float a = d.x * d.x + d.z * d.z;
            if (a < 1e-7f) continue;
            float b = 2.0f * (ox * d.x + oz * d.z);
            float c = ox * ox + oz * oz - r * r;
            float disc = b * b - 4.0f * a * c;
            if (disc < 0.0f) continue;
            float s = sqrtf(disc);
            float t = (-b - s) / (2.0f * a);
            if (t < 0.0f) t = (-b + s) / (2.0f * a);
            if (t <= 0.02f || t >= best) continue;
            float y = o.y + d.y * t;
            if (y >= p->pos.y && y <= p->pos.y + p->size.y) best = t;
        } else {
            float minx = p->pos.x - p->size.x * 0.5f, maxx = p->pos.x + p->size.x * 0.5f;
            float miny = p->pos.y, maxy = p->pos.y + p->size.y;
            float minz = p->pos.z - p->size.z * 0.5f, maxz = p->pos.z + p->size.z * 0.5f;
            float tmin = 0.0f, tmax = best;
            bool ok = true;
            const float oo[3] = { o.x, o.y, o.z };
            const float dd[3] = { d.x, d.y, d.z };
            const float lo[3] = { minx, miny, minz };
            const float hi[3] = { maxx, maxy, maxz };
            for (int a = 0; a < 3 && ok; a++) {
                if (fabsf(dd[a]) < 1e-7f) {
                    if (oo[a] < lo[a] || oo[a] > hi[a]) ok = false;
                } else {
                    float t1 = (lo[a] - oo[a]) / dd[a];
                    float t2 = (hi[a] - oo[a]) / dd[a];
                    if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
                    if (t1 > tmin) tmin = t1;
                    if (t2 < tmax) tmax = t2;
                    if (tmin > tmax) ok = false;
                }
            }
            if (ok && tmin > 0.02f && tmin < best) best = tmin;
        }
    }
    return best;
}

static float RaycastGridWalls(Vector3 o, Vector3 d, float maxDist)
{
    int cx = (int)floorf(o.x / CELL), cy = (int)floorf(o.z / CELL);
    if (!World_InBounds(cx, cy) || World_CellBlocks(cx, cy)) return 0.0f;
    int stepX = d.x > 0.0f ? 1 : -1;
    int stepY = d.z > 0.0f ? 1 : -1;
    float tDeltaX = fabsf(d.x) > 1e-7f ? CELL / fabsf(d.x) : 1e30f;
    float tDeltaZ = fabsf(d.z) > 1e-7f ? CELL / fabsf(d.z) : 1e30f;
    float tMaxX, tMaxZ;
    if (fabsf(d.x) > 1e-7f) {
        float boundary = d.x > 0.0f ? (cx + 1) * CELL : cx * CELL;
        tMaxX = (boundary - o.x) / d.x;
    } else tMaxX = 1e30f;
    if (fabsf(d.z) > 1e-7f) {
        float boundary = d.z > 0.0f ? (cy + 1) * CELL : cy * CELL;
        tMaxZ = (boundary - o.z) / d.z;
    } else tMaxZ = 1e30f;

    for (int i = 0; i < 256; i++) {
        float t;
        if (tMaxX < tMaxZ) {
            t = tMaxX; tMaxX += tDeltaX; cx += stepX;
        } else {
            t = tMaxZ; tMaxZ += tDeltaZ; cy += stepY;
        }
        if (t > maxDist) return maxDist;
        if (!World_InBounds(cx, cy)) return t;
        if (World_CellBlocks(cx, cy)) return t;
    }
    return maxDist;
}

float World_RaycastWalls(Vector3 o, Vector3 d, float maxDist, bool *outHit)
{
    float tw = RaycastGridWalls(o, d, maxDist);
    float tp = RaycastProps(o, d, tw);
    float t = tp < tw ? tp : tw;
    bool hit = t < maxDist;
    if (outHit) *outHit = hit;
    return hit ? t : maxDist;
}

float World_Raycast(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal)
{
    bool wallHit = false;
    float best = World_RaycastWalls(origin, dir, maxDist, &wallHit);
    bool hit = wallHit;
    bool isWall = wallHit;
    Vector3 n = { 0.0f, 0.0f, 0.0f };
    if (wallHit) n = Vector3Negate(dir);
    if (!wallHit) best = maxDist;

    if (dir.y < -1e-5f) {
        float tf = (0.0f - origin.y) / dir.y;
        if (tf > 0.0f && tf < best) { best = tf; hit = true; isWall = false; n = (Vector3){ 0, 1, 0 }; }
    }
    int ocx = (int)floorf(origin.x / CELL), ocy = (int)floorf(origin.z / CELL);
    if (dir.y > 1e-5f && World_InBounds(ocx, ocy) && World_IsFloorChar(g_map[ocy][ocx]) && !World_IsOutdoorCell(ocx, ocy)) {
        float tc = (WALL_HEIGHT - origin.y) / dir.y;
        if (tc > 0.0f && tc < best) { best = tc; hit = true; isWall = false; n = (Vector3){ 0, -1, 0 }; }
    }
    if (outHit) *outHit = hit;
    if (outWall) *outWall = isWall;
    if (outNormal) *outNormal = n;
    return best;
}

bool World_HasLOS(Vector3 a, Vector3 b)
{
    Vector3 d = Vector3Subtract(b, a);
    float len = Vector3Length(d);
    if (len < 0.05f) return true;
    d.x /= len; d.y /= len; d.z /= len;
    bool hit = false;
    World_RaycastWalls(a, d, len - 0.05f, &hit);
    return !hit;
}

/* ------------------------------------------------------------------------- */
/* Baked lighting                                                            */
/* ------------------------------------------------------------------------- */
static inline float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

Color World_LightAt(Vector3 p, bool outdoor)
{
    float r = outdoor ? 0.335f : 0.135f;
    float g = outdoor ? 0.385f : 0.135f;
    float b = outdoor ? 0.565f : 0.215f;

    for (int i = 0; i < g_torchCount; i++) {
        const StaticLight *L = &g_torches[i].light;
        if (L->intensity <= 0.0f) continue;
        float dx = p.x - L->pos.x, dy = p.y - L->pos.y, dz = p.z - L->pos.z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= L->radius * L->radius) continue;
        float f = 1.0f - sqrtf(d2) / L->radius;
        float a = f * f * L->intensity;
        r += (L->color.r / 255.0f) * a;
        g += (L->color.g / 255.0f) * a;
        b += (L->color.b / 255.0f) * a;
    }
    for (int i = 0; i < g_extraLightCount; i++) {
        const StaticLight *L = &g_extraLights[i];
        float dx = p.x - L->pos.x, dy = p.y - L->pos.y, dz = p.z - L->pos.z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 >= L->radius * L->radius) continue;
        float f = 1.0f - sqrtf(d2) / L->radius;
        float a = f * f * L->intensity;
        r += (L->color.r / 255.0f) * a;
        g += (L->color.g / 255.0f) * a;
        b += (L->color.b / 255.0f) * a;
    }
    Color c;
    c.r = (unsigned char)(Clamp01(r) * 255.0f);
    c.g = (unsigned char)(Clamp01(g) * 255.0f);
    c.b = (unsigned char)(Clamp01(b) * 255.0f);
    c.a = 255;
    return c;
}

/* ------------------------------------------------------------------------- */
/* World mesh construction                                                   */
/* ------------------------------------------------------------------------- */
static Batch *GetBatch(int tex)
{
    for (int i = 0; i < s_batchCount; i++) if (s_batches[i].tex == tex) return &s_batches[i];
    if (s_batchCount >= MAX_WORLD_BATCHES) return NULL;
    Batch *b = &s_batches[s_batchCount++];
    memset(b, 0, sizeof(*b));
    b->tex = tex;
    return b;
}

static void PushQuad(Batch *b, const Vector3 p[4], const Vector2 uv[4], const Color c[4])
{
    if (!b) return;
    if (b->count >= b->cap) {
        int nc = b->cap ? b->cap * 2 : 256;
        Quad *nq = (Quad *)realloc(b->q, sizeof(Quad) * nc);
        if (!nq) return;
        b->q = nq; b->cap = nc;
    }
    Quad *q = &b->q[b->count++];
    for (int i = 0; i < 4; i++) { q->p[i] = p[i]; q->uv[i] = uv[i]; q->c[i] = c[i]; }
}

static void AddFloorCell(int cx, int cy, char ch, bool ceilingToo)
{
    float x0 = cx * CELL, x1 = (cx + 1) * CELL;
    float z0 = cy * CELL, z1 = (cy + 1) * CELL;
    bool outdoor = (ch == '.' || ch == ',');
    int ftex = World_FloorTexChar(ch);
    Batch *fb = GetBatch(ftex);
    /* counter-clockwise seen from above so the floor is front-facing */
    Vector3 fp[4] = { {x0,0,z1}, {x1,0,z1}, {x1,0,z0}, {x0,0,z0} };
    Vector2 fuv[4] = { {0,2}, {2,2}, {2,0}, {0,0} };
    Color fc[4]; for (int i = 0; i < 4; i++) fc[i] = World_LightAt(fp[i], outdoor);
    PushQuad(fb, fp, fuv, fc);

    if (!outdoor && ceilingToo) {
        int ctex = World_CeilTexForFloor(ch);
        Batch *cb = GetBatch(ctex);
        /* front-facing seen from below */
        Vector3 cp[4] = { {x0,WALL_HEIGHT,z1}, {x0,WALL_HEIGHT,z0}, {x1,WALL_HEIGHT,z0}, {x1,WALL_HEIGHT,z1} };
        Vector2 cuv[4] = { {0,2}, {0,0}, {2,0}, {2,2} };
        Color cc[4]; for (int i = 0; i < 4; i++) cc[i] = World_LightAt(cp[i], false);
        PushQuad(cb, cp, cuv, cc);
    }
}

static void AddWallFace(int cx, int cy, int dx, int dz, char ch)
{
    int ncx = cx + dx, ncy = cy + dz;
    if (!World_InBounds(ncx, ncy)) return;
    char nf = g_map[ncy][ncx];
    if (!World_IsFloorChar(nf)) return;
    bool outdoor = World_IsOutdoorCell(ncx, ncy);
    int tex = WallTexChar(ch);
    Batch *b = GetBatch(tex);
    if (!b) return;

    bool fit = (ch == 'D' || ch == 'X' || ch == 'W');
    float vMax = fit ? 1.0f : 2.0f;
    float x0 = cx * CELL, x1 = (cx + 1) * CELL;
    float z0 = cy * CELL, z1 = (cy + 1) * CELL;
    Vector3 a, bb;
    /* Winding chosen so every face's front points towards the neighbouring
     * floor cell (the direction from which the player sees it). */
    if (dz == -1) { a = (Vector3){ x1, 0, z0 }; bb = (Vector3){ x0, 0, z0 }; }
    else if (dz == 1) { a = (Vector3){ x0, 0, z1 }; bb = (Vector3){ x1, 0, z1 }; }
    else if (dx == -1) { a = (Vector3){ x0, 0, z0 }; bb = (Vector3){ x0, 0, z1 }; }
    else { a = (Vector3){ x1, 0, z1 }; bb = (Vector3){ x1, 0, z0 }; }

    const int segs = fit ? 2 : 3;
    for (int s = 0; s < segs; s++) {
        float t0 = (float)s / segs, t1 = (float)(s + 1) / segs;
        Vector3 p[4];
        p[0] = (Vector3){ a.x, WALL_HEIGHT * t0, a.z };
        p[1] = (Vector3){ bb.x, WALL_HEIGHT * t0, bb.z };
        p[2] = (Vector3){ bb.x, WALL_HEIGHT * t1, bb.z };
        p[3] = (Vector3){ a.x, WALL_HEIGHT * t1, a.z };
        Vector2 uv[4] = { { 0, (1.0f - t0) * vMax }, { 1, (1.0f - t0) * vMax }, { 1, (1.0f - t1) * vMax }, { 0, (1.0f - t1) * vMax } };
        Color c[4];
        for (int i = 0; i < 4; i++) c[i] = World_LightAt(p[i], outdoor);
        PushQuad(b, p, uv, c);
    }
}

static void FreeBatches(void)
{
    for (int i = 0; i < s_batchCount; i++) {
        if (s_batches[i].hasMesh) UnloadMesh(s_batches[i].mesh);
        free(s_batches[i].q);
        memset(&s_batches[i], 0, sizeof(Batch));
    }
    s_batchCount = 0;
}

static void UploadBatch(Batch *b)
{
    if (b->count == 0) return;
    int vc = b->count * 6;
    Mesh mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.vertexCount = vc;
    mesh.triangleCount = b->count * 2;
    mesh.vertices = (float *)MemAlloc(sizeof(float) * 3 * vc);
    mesh.texcoords = (float *)MemAlloc(sizeof(float) * 2 * vc);
    mesh.colors = (unsigned char *)MemAlloc(sizeof(unsigned char) * 4 * vc);
    int vi = 0;
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int qi = 0; qi < b->count; qi++) {
        const Quad *q = &b->q[qi];
        for (int k = 0; k < 6; k++) {
            int c = order[k];
            mesh.vertices[vi * 3 + 0] = q->p[c].x;
            mesh.vertices[vi * 3 + 1] = q->p[c].y;
            mesh.vertices[vi * 3 + 2] = q->p[c].z;
            mesh.texcoords[vi * 2 + 0] = q->uv[c].x;
            mesh.texcoords[vi * 2 + 1] = q->uv[c].y;
            mesh.colors[vi * 4 + 0] = q->c[c].r;
            mesh.colors[vi * 4 + 1] = q->c[c].g;
            mesh.colors[vi * 4 + 2] = q->c[c].b;
            mesh.colors[vi * 4 + 3] = 255;
            vi++;
        }
    }
    UploadMesh(&mesh, false);
    b->mesh = mesh;
    b->hasMesh = true;
}

void World_RebuildVisuals(void)
{
    if (!s_matInit) {
        for (int i = 0; i < TEX_COUNT; i++) {
            s_mat[i] = LoadMaterialDefault();
            s_mat[i].shader = g_worldShader;
            s_mat[i].maps[MATERIAL_MAP_DIFFUSE].texture = g_texWorld[i];
            s_mat[i].maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
        }
        s_matInit = true;
    }
    if (!s_barrelInit) {
        s_barrelMesh = GenMeshCylinder(0.5f, 1.0f, 12);
        UploadMesh(&s_barrelMesh, false);
        s_barrelInit = true;
    }

    FreeBatches();

    for (int cy = 0; cy < MAP_H; cy++) {
        for (int cx = 0; cx < MAP_W; cx++) {
            char ch = g_map[cy][cx];
            if (World_IsFloorChar(ch)) {
                AddFloorCell(cx, cy, ch, true);
            } else {
                AddWallFace(cx, cy, 0, -1, ch);
                AddWallFace(cx, cy, 0, 1, ch);
                AddWallFace(cx, cy, -1, 0, ch);
                AddWallFace(cx, cy, 1, 0, ch);
            }
        }
    }
    for (int i = 0; i < s_batchCount; i++) UploadBatch(&s_batches[i]);
    TraceLog(LOG_INFO, "World meshes rebuilt: %d batches", s_batchCount);
}

void World_DrawBatches(void)
{
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SetShaderValue(g_worldShader, g_locTint, white, SHADER_UNIFORM_VEC4);
    for (int i = 0; i < s_batchCount; i++) {
        Batch *b = &s_batches[i];
        if (!b->hasMesh) continue;
        DrawMesh(b->mesh, s_mat[b->tex], MatrixIdentity());
    }
}

void World_DrawProps(void)
{
    for (int i = 0; i < g_propCount; i++) {
        const Prop *p = &g_props[i];
        int tex = p->tex;
        if (tex < 0 || tex >= TEX_COUNT) continue;
        Matrix mat = MatrixMultiply(MatrixScale(p->size.x, p->size.y, p->size.z),
                                    MatrixTranslate(p->pos.x, p->pos.y + p->size.y * 0.5f, p->pos.z));
        Mesh mesh = p->round ? s_barrelMesh : (Mesh){ 0 };
        if (!p->round) {
            bool outdoor = World_IsOutdoorCell((int)floorf(p->pos.x / CELL), (int)floorf(p->pos.z / CELL));
            Color L = World_LightAt((Vector3){ p->pos.x, p->pos.y + p->size.y * 0.45f, p->pos.z }, outdoor);
            float tint[4] = {
                (L.r / 255.0f) * (p->tint.r / 255.0f),
                (L.g / 255.0f) * (p->tint.g / 255.0f),
                (L.b / 255.0f) * (p->tint.b / 255.0f),
                1.0f
            };
            SetShaderValue(g_worldShader, g_locTint, tint, SHADER_UNIFORM_VEC4);
            /* Unit cube is regenerated once and cached below. */
            static Mesh cube = { 0 };
            static bool cubeInit = false;
            if (!cubeInit) { cube = GenMeshCube(1.0f, 1.0f, 1.0f); UploadMesh(&cube, false); cubeInit = true; }
            DrawMesh(cube, s_mat[tex], mat);
        } else {
            bool outdoor = World_IsOutdoorCell((int)floorf(p->pos.x / CELL), (int)floorf(p->pos.z / CELL));
            Color L = World_LightAt((Vector3){ p->pos.x, p->pos.y + p->size.y * 0.45f, p->pos.z }, outdoor);
            float tint[4] = {
                (L.r / 255.0f) * (p->tint.r / 255.0f),
                (L.g / 255.0f) * (p->tint.g / 255.0f),
                (L.b / 255.0f) * (p->tint.b / 255.0f),
                1.0f
            };
            SetShaderValue(g_worldShader, g_locTint, tint, SHADER_UNIFORM_VEC4);
            DrawMesh(mesh, s_mat[tex], mat);
        }
    }
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    SetShaderValue(g_worldShader, g_locTint, white, SHADER_UNIFORM_VEC4);
}

const char *World_ZoneName(Vector3 pos)
{
    int x = (int)floorf(pos.x / CELL), y = (int)floorf(pos.z / CELL);
    if (y >= 2 && y <= 6 && x >= 16 && x <= 23) return "黑曜圣所";
    if (y >= 6 && y <= 16 && x >= 10 && x <= 31) return "地下墓穴";
    if (y >= 15 && y <= 24 && x >= 28 && x <= 38) return "沉钟礼拜堂";
    if (y >= 17 && y <= 24 && x >= 11 && x <= 28) return "古堡大厅";
    if (y >= 17 && y <= 24 && x >= 5 && x <= 11) return "军械库";
    if (y >= 19 && y <= 23 && x >= 1 && x <= 5) return "密室";
    return "黑曜前庭";
}
