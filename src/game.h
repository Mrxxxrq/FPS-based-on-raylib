#ifndef OBSIDIAN_KEEP_GAME_H
#define OBSIDIAN_KEEP_GAME_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include "raylib.h"
#include "raymath.h"

/* ------------------------------------------------------------------------- */
/* Constants                                                                 */
/* ------------------------------------------------------------------------- */
#define SCREEN_W 1280
#define SCREEN_H 800
#define RENDER_W 640
#define RENDER_H 400
#define CELL 2.2f
#define WALL_HEIGHT 4.4f
#define MAP_W 40
#define MAP_H 36
#define TAU 6.28318530718f
#define PI_F 3.14159265359f

#define MAX_ENEMIES 40
#define MAX_PICKUPS 72
#define MAX_PARTICLES 320
#define MAX_FX_MARKS 24
#define MAX_GORE_SPRITES 24
#define MAX_TRACERS 40
#define MAX_TORCHES 56
#define MAX_PROPS 96
#define MAX_EXTRA_LIGHTS 8
#define MAX_MESSAGES 5
#define MAX_WORLD_BATCHES 32

#define PLAYER_RADIUS 0.30f
#define PLAYER_EYE 1.65f
#define PLAYER_CROUCH_EYE 1.12f

/* Path conventions (template: resource_dir.h)
 * main() calls SearchAndSetResourceDir("resources") before loading anything,
 * so the process working directory is resources/ for the rest of the run and
 * every asset path in the code is relative to it, e.g. "textures/wall_stone.png",
 * "shaders/world.vs", "audio/pistol.wav".  The keep's whole assets tree lives
 * in that one resources/ folder.
 * Screenshots are written to the project-level screenshots/ folder next to
 * resources/; main() resolves it once into g_screenshotDir (absolute, because
 * raylib prefixes relative export paths with the current directory). */
#define SHOT_DIR_MAX 512

/* ------------------------------------------------------------------------- */
/* Enumerations                                                              */
/* ------------------------------------------------------------------------- */
typedef enum GameState {
    STATE_TITLE = 0,
    STATE_HELP,
    STATE_PLAYING,
    STATE_PAUSED,
    STATE_DEAD,
    STATE_VICTORY
} GameState;

typedef enum WorldTexId {
    TEX_WALL_STONE = 0,
    TEX_WALL_STONE_ROUGH,
    TEX_WALL_BRICK,
    TEX_WALL_DARK,
    TEX_WALL_CURSED,
    TEX_WALL_SECRET,
    TEX_WALL_WINDOW,
    TEX_DOOR_WOOD,
    TEX_DOOR_GATE,
    TEX_FLOOR_COBBLE,
    TEX_FLOOR_FLAG,
    TEX_FLOOR_WOOD,
    TEX_FLOOR_WOOD_DARK,
    TEX_FLOOR_TILE,
    TEX_FLOOR_CRYPT,
    TEX_FLOOR_CARPET,
    TEX_FLOOR_STEP,
    TEX_CEIL_WOOD,
    TEX_CEIL_STONE,
    TEX_CRATE,
    TEX_BARREL,
    TEX_COUNT
} WorldTexId;

typedef enum PickupKind {
    PICKUP_HEALTH_S = 0,
    PICKUP_HEALTH_L,
    PICKUP_ARMOR,
    PICKUP_AMMO_BULLETS,
    PICKUP_AMMO_SHELLS,
    PICKUP_AMMO_SMG,
    PICKUP_WEAPON_SHOTGUN,
    PICKUP_WEAPON_SMG,
    PICKUP_SIGIL,
    PICKUP_KIND_COUNT
} PickupKind;

typedef enum EnemyType {
    ENEMY_GUARD = 0,
    ENEMY_ELITE,
    ENEMY_INQUISITOR
} EnemyType;

typedef enum EnemyState {
    EST_IDLE = 0,
    EST_CHASE,
    EST_ATTACK,
    EST_PAIN,
    EST_DYING,
    EST_DEAD
} EnemyState;

typedef enum SfxId {
    SFX_PISTOL = 0,
    SFX_SHOTGUN,
    SFX_SMG,
    SFX_ENEMY_SHOT,
    SFX_DRY_FIRE,
    SFX_HITMARKER,
    SFX_ENEMY_ALERT,
    SFX_ENEMY_PAIN,
    SFX_ENEMY_DEATH,
    SFX_INQ_ALERT,
    SFX_PLAYER_HURT,
    SFX_STEP_STONE1,
    SFX_STEP_STONE2,
    SFX_STEP_STONE3,
    SFX_STEP_STONE4,
    SFX_STEP_WOOD1,
    SFX_STEP_WOOD2,
    SFX_STEP_WOOD3,
    SFX_STEP_WOOD4,
    SFX_STEP_CARPET1,
    SFX_STEP_CARPET2,
    SFX_STEP_CARPET3,
    SFX_STEP_CARPET4,
    SFX_RELOAD,
    SFX_SWITCH,
    SFX_PICK_HEALTH,
    SFX_PICK_AMMO,
    SFX_PICK_ARMOR,
    SFX_PICK_SIGIL,
    SFX_VICTORY,
    SFX_DOOR,
    SFX_GATE,
    SFX_SECRET,
    SFX_UI_MOVE,
    SFX_UI_SELECT,
    SFX_IMPACT_STONE,
    SFX_IMPACT_WOOD,
    SFX_IMPACT_KILL,
    SFX_SHELL,
    SFX_CRATE_BREAK,
    SFX_BARREL_BREAK,
    SFX_COUNT
} SfxId;

typedef enum IconId {
    ICON_HEALTH = 0,
    ICON_ARMOR,
    ICON_AMMO,
    ICON_SIGIL,
    ICON_SKULL,
    ICON_COUNT
} IconId;

/* ------------------------------------------------------------------------- */
/* Game-level state                                                          */
/* ------------------------------------------------------------------------- */
typedef struct GameGlobal {
    GameState state;
    float time;           /* seconds since launch */
    float stateTime;      /* seconds in current state */
    float playTime;       /* active mission time */
    int menuIndex;
    int totalEnemies;
    int kills;
    int score;
    int shotsFired;
    int shotsHit;
    float damageTaken;
    bool victorySoundPlayed;
    float clearDelay;
    bool quitRequested;   /* set by the "quit" menu entries, read by main.c */
    bool cheatOrTest;     /* clear full-score runs from modified/test sessions */
    float hitStop;        /* brief simulation freeze on heavy hits (seconds) */
} GameGlobal;

extern GameGlobal g_game;

/* Absolute output folder for F12 / AutoShot screenshots (set up in main.c). */
extern char g_screenshotDir[SHOT_DIR_MAX];

/* ------------------------------------------------------------------------- */
/* Level data                                                                */
/* ------------------------------------------------------------------------- */
typedef struct StaticLight {
    Vector3 pos;
    Color color;
    float radius;
    float intensity;
} StaticLight;

typedef struct Torch {
    Vector3 pos;      /* sconce bottom anchor (cell coords converted to world) */
    float scale;
    bool brazier;
    StaticLight light;
    float seed;
} Torch;

/* Prop surface materials (bullet impacts, debris and destruction audio). */
enum { PROP_MAT_STONE = 0, PROP_MAT_WOOD, PROP_MAT_METAL };

typedef struct Prop {
    Vector3 pos;      /* center XZ, bottom Y (world meters, always resting on its support) */
    Vector3 size;     /* full extents */
    int tex;
    bool solid;
    bool round;
    Color tint;
    float hp;         /* remaining hit points: >0 breakable, 0 destroyed, <0 indestructible */
    float maxHp;
    unsigned char mat;   /* PROP_MAT_* */
    int loot;            /* loot table id consumed by Level_OnPropDestroyed (0 = none) */
    float shake;         /* short hit-wobble timer (purely visual) */
} Prop;

typedef struct Pickup {
    bool active;
    PickupKind kind;
    Vector3 pos;      /* x, baseY, z */
    float phase;
    float age;
} Pickup;

typedef struct Particle {
    Vector3 pos;
    Vector3 vel;
    float life;
    float maxLife;
    float size;
    float gravity;
    Color color;
    bool ember;
} Particle;

typedef struct Tracer {
    Vector3 a;
    Vector3 b;
    float life;
    float maxLife;
    Color color;
} Tracer;

typedef struct Message {
    char text[160];
    Color color;
    float life;
    float maxLife;
} Message;

typedef struct DevMode {
    bool used;           /* any cheat action taken in this session */
    bool invulnerable;   /* 生命不减 */
    bool infiniteAmmo;   /* 无限弹药 */
    bool oneShot;        /* 一击必杀 */
    bool allSigils;      /* 万能圣印 */
    bool unlocked;       /* all three weapons unlocked this session */
    bool unlockedWeapons[3];
} DevMode;

typedef enum DevAction {
    DEV_TOGGLE_INVULNERABLE = 0,
    DEV_TOGGLE_AMMO,
    DEV_TOGGLE_ONESHOT,
    DEV_TOGGLE_SIGILS,
    DEV_UNLOCK_WEAPONS,
    DEV_REFILL_HEALTH,
    DEV_RESTOCK,
    DEV_CLOSE
} DevAction;

typedef struct DevState {
    bool open;
    int selected;
    float notice;
    char noticeText[128];
    int openedFrom;      /* GameState captured when the panel was opened */
    int keyBuf[3];
    int keyCount;
    float keyTime;       /* seconds since the first key of the secret code */
    int heldDir;         /* let go of one direction before the other repeats */
} DevState;

typedef struct Impact {
    bool active;
    Vector3 pos, normal;
    float age, life;
    Color color;
    int surface;         /* 0 stone, 1 timber/crate, 2 steel */
    float size;
    float rot;
} Impact;

/* Short-lived camera-facing blood/gore bursts layered over the particle sim. */
typedef struct GoreSprite {
    bool active;
    Vector3 pos, vel;
    float age, life;
    float size, grow;
    float rot, rotVel;
    Color color;
} GoreSprite;

typedef struct ShotFeedback {
    float recoil;
    float hitSide;
    float hitStrength;
    float kill;
    float head;
    bool hit;
    bool killed;
    bool headshot;
    float muzzleLight;
    float muzzleSize;
    float shakeAmount;
    float aimSpread;
    int combo;
    float comboTime;
    float damagePop;
    bool left;
} ShotFeedback;

typedef struct Player {
    Vector3 pos;          /* feet */
    float yaw;
    float pitch;
    float vx, vy, vz;
    bool onGround;
    bool crouch;
    float eyeOffset;
    float bobPhase;
    float bobAmount;
    float stepTimer;
    float landKick;

    float health;
    float armor;
    bool dead;

    int weapon;           /* current weapon 0..2 */
    bool owned[3];
    int mag[3];
    int reserve[3];
    float fireCooldown;
    float reloadTimer;
    bool reloading;
    float switchTimer;    /* unused legacy field kept for layout stability */
    float kickPitch, kickYaw;
    float kickVelPitch, kickVelYaw;
    float muzzleTimer;
    float muzzleSide;
    float viewKick;
    float hitMarker;
    float headMarker;
    bool hitMarkerKill;
    bool hitMarkerHead;
    float hurtFlash;
    float shake;
    float lastDamageTime;

    int sigils;
    int interactKind;     /* 0 none, 1 door, 2 gate locked, 3 gate ready, 4 secret */
    int interactCx, interactCy;
    char interactPrompt[128];
    float adrPitch;       /* unused helper for gun sway */
    int switchTarget;
    float equipPhase;
    bool holstering;
    bool triggerLatched;
    float muzzlePitch;
    float shellTimer;
    float pumpTimer;
    float sprintBlend;
    float landImpact;
    float weaponHistory[3];
    float hitAge;
    float healthEcho;
    float armorEcho;
    float aimSwayX, aimSwayY;
    float inertiaX, inertiaY;
    float bobBlendX, bobBlendY;
    float headshotLock;   /* the final-hit badge keeps head/kill distinct */
    float fovKick;        /* temporary FOV punch when firing */
    int smgCycle;         /* alternates the two chaingun firing frames */
    float flashFade;      /* residual 2D muzzle-light on the weapon sprite */
    ShotFeedback shot;
} Player;

typedef struct WeaponDef {
    const char *nameCN;
    const char *nameEN;
    int magSize;
    int maxReserve;
    int pellets;
    float damage;
    float spreadDeg;
    float fireDelay;
    float reloadTime;
    bool autoFire;
    float range;
    float recoilPitch;
    float recoilYaw;
    SfxId sound;
    int viewTex;          /* index into g_texView */
    float headMult;
} WeaponDef;

typedef struct Enemy {
    bool active;
    EnemyType type;
    EnemyState state;
    Vector3 pos;             /* feet on the floor */
    float facingYaw;         /* sprite facing, 0 = north, + = clockwise/east */
    float hp, maxHp;
    float speed, radius, height, scale;
    float attackRange, damage;
    float fireCooldown;      /* pause between bursts */
    float aimTimer;          /* delay before the next shot in the burst */
    int burstLeft;
    float shotInterval;
    float spreadDeg;
    int burstCount;
    float stateTimer;
    float animTime;
    float painTimer;
    float hurtFlash;
    float muzzleTimer;       /* > 0 while the enemy is firing (drives flash) */
    float homeYaw;           /* original spawn facing, used for idle sway */
    float idleYawOffset;
    float alertSoundTimer;
    bool didAlertSound;
    bool countedKill;
    float distanceToPlayer;
    bool hasLOS;
    /* derived sprite frame */
    int frameRow, frameCol;
    float frameTimer;
    int walkFrame;
} Enemy;

extern const WeaponDef g_weaponDefs[3];

/* ------------------------------------------------------------------------- */
/* Shared globals (defined in their owning modules)                          */
/* ------------------------------------------------------------------------- */
extern char g_map[MAP_H][MAP_W + 1];
extern bool g_doorOpen[MAP_W][MAP_H];
extern char g_doorFloor[MAP_W][MAP_H];

extern Player g_player;
extern Enemy g_enemies[MAX_ENEMIES];
extern int g_enemyCount;
extern Torch g_torches[MAX_TORCHES];
extern int g_torchCount;
extern StaticLight g_extraLights[MAX_EXTRA_LIGHTS];
extern int g_extraLightCount;
extern Prop g_props[MAX_PROPS];
extern int g_propCount;
extern Pickup g_pickups[MAX_PICKUPS];
extern Particle g_particles[MAX_PARTICLES];
extern Tracer g_tracers[MAX_TRACERS];
extern Message g_messages[MAX_MESSAGES];

/* ------------------------------------------------------------------------- */
/* assets.c                                                                  */
/* ------------------------------------------------------------------------- */
extern Texture2D g_texWorld[TEX_COUNT];
extern Texture2D g_texEnemyGuard;
extern Texture2D g_texEnemyElite;
extern Texture2D g_texSky;
extern Texture2D g_texView[3];       /* idle first-person frames */
extern Texture2D g_texViewFire[3];   /* firing frames (pistol / shotgun / chaingun A) */
extern Texture2D g_texViewB[3];      /* chaingun firing frame B (slot 2 only) */
extern Texture2D g_texPickup[PICKUP_KIND_COUNT];
extern Texture2D g_texBanner;
extern Texture2D g_texFlame;
extern Texture2D g_texTorch;
extern Texture2D g_texPortal;
extern Texture2D g_texMuzzle;
extern Texture2D g_texMuzzleStar;
extern Texture2D g_texBulletHole;
extern Texture2D g_texBloodSplat;
extern Texture2D g_texSmoke;
extern Texture2D g_texCrosshair;
extern Texture2D g_texIcon[ICON_COUNT];
extern Texture2D g_texWeaponUI[3];
/* Pixel UI kit: Dark Dwellers GUI (CC0, tiopalada) */
extern Texture2D g_texUiPanelA, g_texUiPanelC, g_texUiPanelE;
extern Texture2D g_texUiBtnA, g_texUiBtnC, g_texUiBtnD, g_texUiBtnE;
extern Texture2D g_texUiHeaderC, g_texUiHeaderE, g_texUiBar;
extern Font g_fontHud;
extern Font g_fontBig;
extern Font g_fontTitle;
extern Font g_fontHeading;
extern Sound g_sfx[SFX_COUNT];
extern Music g_musicAmbient;
extern Music g_musicOrgan;
extern Shader g_worldShader;
extern Shader g_spriteShader;
extern Shader g_propShader;
extern Shader g_postShader;
extern RenderTexture2D g_target;
extern Camera3D g_renderCam;
extern Mesh g_quadMesh;
extern Material g_quadMat;
extern int g_locFogColor;
extern int g_locFogStart;
extern int g_locFogEnd;
extern int g_locFogDensity;
extern int g_locTint;
extern int g_locUvRect;
extern int g_locAlphaCut;
extern int g_propLocFogColor, g_propLocFogStart, g_propLocFogEnd, g_propLocFogDensity, g_propLocTint, g_propLocSize, g_propLocLocal;
extern int g_sprLocFogColor, g_sprLocFogStart, g_sprLocFogEnd, g_sprLocFogDensity;
extern int g_sprLocTint, g_sprLocUvRect, g_sprLocAlphaCut;
extern int g_postTime, g_postDamage, g_postLowHealth, g_postMuzzle;
extern float g_spriteViewYaw;   /* camera yaw used to pick sprite facing columns */
extern DevMode g_dev;
extern DevState g_devUI;
extern Impact g_impacts[MAX_FX_MARKS];
extern GoreSprite g_gore[MAX_GORE_SPRITES];

void Assets_Load(void);
void Assets_Unload(void);
void Assets_InitMeshes(void);
void Assets_SetCursorVisible(bool visible);
void Assets_PlaySfx(SfxId id, float volume);
void Assets_PlaySfxPitch(SfxId id, float volume, float pitch);

/* ------------------------------------------------------------------------- */
/* world.c                                                                   */
/* ------------------------------------------------------------------------- */
bool World_LoadMap(const char *path);
bool World_InBounds(int cx, int cy);
char World_Cell(int cx, int cy);
bool World_IsFloorChar(char c);
bool World_IsWallChar(char c);
bool World_IsOutdoorCell(int cx, int cy);
bool World_CellBlocks(int cx, int cy);
bool World_NavBlocked(int cx, int cy);
bool World_BlockedAt(float x, float z, float radius);
bool World_MoveActor(Vector3 *pos, float dx, float dz, float radius);
int World_FloorTexChar(char c);
int World_CeilTexForFloor(char c);
Color World_LightAt(Vector3 p, bool outdoor);
void World_RebuildNav(void);
void World_RebuildVisuals(void);
void World_OpenArea(int cx, int cy);
float World_Raycast(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal);
float World_RaycastEx(Vector3 origin, Vector3 dir, float maxDist, bool *outHit, bool *outWall, Vector3 *outNormal, int *outProp);
void World_DamageProp(int idx, float dmg, Vector3 hitPos, Vector3 dir);
void World_PruneProps(float dt);
float World_RaycastWalls(Vector3 origin, Vector3 dir, float maxDist, bool *outHit);
bool World_HasLOS(Vector3 a, Vector3 b);
void World_DrawBatches(void);
void World_DrawProps(void);
bool World_PointIndoor(float x, float z);
const char *World_ZoneName(Vector3 pos);

/* ------------------------------------------------------------------------- */
/* fx.c (particles, tracers, messages and pickups)                           */
/* ------------------------------------------------------------------------- */
void FX_Reset(void);
void FX_Update(float dt);
void FX_SpawnBlood(Vector3 pos, Vector3 dir, int count);
void FX_SpawnSparks(Vector3 pos, Vector3 dir, int count, Color base, bool cool);
void FX_SpawnDust(Vector3 pos, int count, Color color);
void FX_AddTracer(Vector3 a, Vector3 b, Color color, float life);
void FX_DrawTracers(void);
void FX_DrawParticles(Camera3D cam);
void FX_Message(const char *text, Color color, float duration);
void FX_DrawMessages(void);
void FX_SpawnMuzzleSmoke(Vector3 pos, Vector3 dir, Color color);
void FX_DrawImpacts(void);
void FX_SpawnImpact(Vector3 pos, Vector3 normal, bool wood, bool metal);
void FX_SpawnImpactSmoke(Vector3 pos, Vector3 normal, bool wood);
void FX_SpawnGore(Vector3 pos, Vector3 dir, int count, bool head, bool killed);
void FX_SpawnGoreSplat(Vector3 pos, Vector3 dir, float size, bool head, bool killed);
void FX_SpawnDebris(Vector3 pos, Vector3 dir, int material, int count, bool heavy);
void FX_UpdateMarks(float dt);
void Impacts_Reset(void);

void Pickups_Reset(void);
bool Pickup_Spawn(PickupKind kind, float cellX, float cellZ, float baseY);
void Pickup_SpawnWorld(PickupKind kind, Vector3 pos);
void Pickup_DropLoot(Vector3 pos, EnemyType type);
void Pickup_UpdateAll(float dt);
void Pickup_DrawAll(Camera3D cam, Vector3 camPos, float time);

/* ------------------------------------------------------------------------- */
/* enemy.c                                                                   */
/* ------------------------------------------------------------------------- */
void Enemy_ResetAll(void);
bool Enemy_Spawn(EnemyType type, float cellX, float cellZ, float yawDeg);
void Enemy_UpdateAll(float dt);
void Enemy_TakeDamage(Enemy *e, float dmg, bool head, Vector3 dir);
Enemy *Enemy_Raycast(Vector3 origin, Vector3 dir, float maxDist, float *outDist, bool *outHead, Vector3 *outPoint);
void Enemy_AlertNoise(Vector3 pos, float radius);
void Enemy_RebuildField(Vector3 target, int dist[MAP_H][MAP_W]);
void Enemy_GetFrame(const Enemy *e, int *row, int *col);
Enemy *Enemy_GetBoss(void);
Texture2D Enemy_GetTexture(EnemyType type);

/* ------------------------------------------------------------------------- */
/* level.c                                                                   */
/* ------------------------------------------------------------------------- */
void Level_ResetDynamic(void);
void Level_ReloadLayoutAndSpawn(void);
void Level_OnPropDestroyed(const Prop *p, Vector3 at);
Vector3 Level_CellPos(float cx, float cz);
float Level_CellX(float cx);
float Level_CellZ(float cz);
const char *Level_PickupTexPath(PickupKind kind);

/* ------------------------------------------------------------------------- */
/* player.c                                                                  */
/* ------------------------------------------------------------------------- */
void Player_ResetForLevel(void);
void Player_Update(float dt);
Camera3D Player_GetCamera(void);
void Player_Damage(float dmg, Vector3 from);
void Player_AddShake(float amount);
bool Player_CanPickup(PickupKind kind);
bool Player_Pickup(PickupKind kind);
void Player_DrawViewModel(void);
void Player_DrawHitmarker(void);
const char *Player_CurrentInteractPrompt(void);
void Player_Interact(void);
void Player_ProbeInteraction(void);
int Player_CurrentWeapon(void);
void Player_RequestWeapon(int slot);
void Player_DrawShotFeedback(void);

/* dev.c: an opt-in session, no command-line flags, persistent files or network. */
void Dev_ResetSession(void);
void Dev_UpdateInput(int state, float dt);
void Dev_Select(int index);
const char *Dev_Options(int index);
bool Dev_IsToggleOn(int index);
bool Dev_IsActionEnabled(int index);
const char *Dev_ToggleLabel(int index);
const char *Dev_PanelHint(void);

/* hud.c : session-local typography for the overlay. */
Font Game_GetUiFont(int kind, int size);
void Game_ReleaseUiFonts(void);

/* ------------------------------------------------------------------------- */
/* render.c                                                                  */
/* ------------------------------------------------------------------------- */
void Render_Init(void);
void Render_Shutdown(void);
void Render_Frame(void);
void Render_DrawBillboard(Texture2D tex, Vector4 uv, Vector3 pos, float w, float h, Color tint);
void Render_DrawViewModelLayer(void);
/* Pixel UI helpers (render.c): 9-slice panel + horizontal 3-slice banner/button. */
void UI_DrawNineSlice(Texture2D tex, Rectangle dst, float srcMargin, float scale, Color tint);
void UI_DrawThreeSlice(Texture2D tex, Rectangle src, float capL, float capR, Rectangle dst, float scale, Color tint);
Camera3D TitleCameraForFx(void);
void Render_DrawViewModelInHud(void); /* internal helper, exported for ordering */
bool Game_IsPlaying(void);

/* ------------------------------------------------------------------------- */
/* game.c (state machine, menus, overlays) + main.c                          */
/* ------------------------------------------------------------------------- */
void Game_Init(void);
void Game_Update(float dt);
void Game_DrawOverlay(void);
void Game_SetState(GameState s);
void Game_StartNew(void);
const char *Game_ObjectiveText(void);
void Game_FormatTime(float seconds, char *out, size_t outSize);

/* autoshot.c (only compiled when built with -DAUTOSHOT) */
void AutoShot_Run(void);

#endif /* OBSIDIAN_KEEP_GAME_H */
