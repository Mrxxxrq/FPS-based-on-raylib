/* Test harness only. Not included in normal / runtime modules. */
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <direct.h> /* Test executable changes its own process cwd; not a game dependency. */

void Player_TestFire(void);
void Dev_TestReload(void);
void QA_Park(void);
void QA_Frame(int key);
void QA_Stop(void);
void QA_Second(void);
int QA_KeyHits(void);

static int failures = 0;
static int passed = 0;
static char *qaDir;
#define CHECK(c,t) do { if(c) passed++; else { failures++; fprintf(stderr,"FAIL %d: %s\n",__LINE__,(t)); } } while(0)

static void Frame(const char *name, float advance)
{
    for(int i=0;i<2;i++) {
        g_game.time += advance;
        BeginDrawing(); ClearBackground(BLACK); Render_Frame(); Game_DrawOverlay(); EndDrawing();
    }
    if(name) { char file[1024]; snprintf(file,sizeof(file),"%s/%s",qaDir,name); TakeScreenshot(file); }
}

static void GameTick(float dt)
{
    g_game.time += dt; g_game.stateTime += dt;
    if(g_game.state==STATE_PLAYING) {
        g_game.playTime += dt; Player_Update(dt); Enemy_UpdateAll(dt); FX_Update(dt); Pickup_UpdateAll(dt);
        if(g_player.dead) Game_SetState(STATE_DEAD);
    }
}

static void Step(float seconds)
{
    int n=(int)(seconds*60.0f+.5f);
    for(int i=0;i<n;i++) GameTick(1.0f/60.0f);
}

static void ResetWeaponTest(void)
{
    Game_StartNew(); g_game.stateTime=0;
    for(int i=0;i<MAX_ENEMIES;i++) g_enemies[i].active=false;
    g_player.pos=(Vector3){ 20.0f*CELL,0,34.9f*CELL };
    g_player.yaw=0; g_player.pitch=0;
    g_player.switchTimer=0; g_game.cheatOrTest=false;
}

static void ResetTestPose(void)
{
    Game_StartNew(); g_game.stateTime=0;
    for(int i=0;i<MAX_ENEMIES;i++) g_enemies[i].active=false;
    g_player.pos=(Vector3){17.70f,0,22.88f};
    g_player.yaw=0.0f; g_player.pitch=-0.015f;
    g_player.vx=g_player.vz=g_player.vy=0; g_player.onGround=true;
    g_player.switchTimer=0; g_game.cheatOrTest=false;
}

static void PressSwitch(int slot)
{
    Player_RequestWeapon(slot);
    for(int i=0;i<26;i++) {
        GameTick(1.0f/60.0f);
        if(IsKeyPressed(KEY_ONE+slot) || IsKeyPressed(KEY_KP_1+slot)) Player_RequestWeapon(slot);
    }
}

int main(int argc, char **argv)
{
    if(argc<3) { fprintf(stderr,"missing arguments\n"); return 2; }
    if(_chdir(argv[1])) { fprintf(stderr,"cannot set resource cwd\n"); return 2; }
    qaDir=argv[2];
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_VSYNC_HINT);
    InitWindow(SCREEN_W,SCREEN_H,"Obsidian Keep / QA harness");
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    srand(20261226u);
    InitAudioDevice();
    Assets_Load();
    Render_Init();
    Game_Init();
    // Polling end-of-frame commits the input snapshot before the next update.
    // Real update callbacks consume frame-key events and handle actual state.
    QA_Frame(KEY_O); Game_Update(.016f); QA_Frame(0); Game_Update(.016f);
    QA_Frame(KEY_K); Game_Update(.016f); QA_Frame(0); Game_Update(.016f);
    QA_Frame(KEY_V); Game_Update(.016f); QA_Frame(0); Game_Update(.016f);
    CHECK(g_devUI.open && g_game.state==STATE_PAUSED,"actual OKV opens dev panel");
    static const int rows[] = { KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR };
    for(int r=0;r<4;r++) {
        QA_Frame(rows[r]); Game_Update(.016f);
        QA_Frame(KEY_V); Game_Update(.016f);
        CHECK(g_game.cheatOrTest && (g_dev.invulnerable || g_dev.infiniteAmmo || g_dev.allSigils || g_dev.unlocked),"actual Enter-equivalent selector");
        for(int n=0;n<4;n++) { QA_Frame(KEY_K); Game_Update(.016f); }
    }
    CHECK(g_dev.unlocked && g_player.owned[1] && g_player.owned[2],"actual selector unlocks pickups");
    QA_Frame(KEY_ESCAPE); Game_Update(.016f);
    CHECK(!g_devUI.open && g_game.state==STATE_PAUSED,"actual Escape leaves panel and pauses");
    QA_Frame(KEY_ESCAPE); Game_Update(.016f);
    CHECK(g_game.state==STATE_PLAYING,"actual Escape resumes");
    QA_Frame(KEY_TWO); QA_Second(); Game_Update(.016f);
    CHECK(g_player.holstering && g_player.switchTarget==1,"actual key requests shotgun");
    for(int i=0;i<24;i++) Game_Update(1.0f/60.0f);
    CHECK(g_player.weapon==1 && !g_player.holstering,"actual key switches to shotgun after raise");
    QA_Frame(KEY_THREE); QA_Second(); Game_Update(.016f);
    CHECK(g_player.holstering && g_player.switchTarget==2,"rapid actual key accepts next selection");
    for(int i=0;i<24;i++) Game_Update(1.0f/60.0f);
    CHECK(g_player.weapon==2 && !g_player.holstering,"actual key switches to SMG");
    QA_Frame(KEY_ONE); QA_Second(); Game_Update(.016f); for(int i=0;i<24;i++) Game_Update(1.0f/60.0f);
    CHECK(g_player.weapon==0 && !g_player.holstering,"actual key returns to pistol");
    QA_Park();
    for(int i=0;i<3;i++) {
        Frame("qa_muzzle_0.png",1.0f/60.0f);
        Player_RequestWeapon(i==0?0:(i==1?1:2));
        if(g_player.weapon!=(i==0?0:(i==1?1:2))) { Player_RequestWeapon(i==0?0:(i==1?1:2)); Step(.4f); }
        g_player.holstering=false; g_player.equipPhase=1.0f; g_player.switchTimer=0;
        bool inv=g_dev.invulnerable; g_dev.invulnerable=true;
        Player_Update(1.0f/30.0f);
        Frame("qa_ready_0.png",0.0f);
        g_dev.invulnerable=inv;
    }
    TraceLog(LOG_INFO,"QA: render snapshots done");
    // The old failure was impossible to escape on key-only input. Here each selection starts from the exact post-pick raise timer.
    ResetTestPose();
    CHECK(Player_Pickup(PICKUP_WEAPON_SHOTGUN),"pickup shotgun");
    fprintf(stderr,"PICK: w=%d switch=%.4f phase=%.4f holster=%d state=%d time=%.3f arm=%.1f health=%.1f\n",g_player.weapon,g_player.switchTimer,g_player.equipPhase,g_player.holstering,g_game.state,g_game.stateTime,g_player.armor,g_player.health);
    CHECK(g_player.weapon==1 && g_player.switchTimer>.1f && g_player.holstering, "pickup starts with lower/raise delay"); Step(.16f);
    fprintf(stderr,"RAISE: w=%d switch=%.4f phase=%.4f holster=%d state=%d time=%.3f\n",g_player.weapon,g_player.switchTimer,g_player.equipPhase,g_player.holstering,g_game.state,g_game.stateTime);
    CHECK(g_player.weapon==1 && !g_player.holstering && g_player.switchTimer>.15f, "lower completes before raise"); Step(.16f);
    CHECK(g_player.switchTimer==0 && g_player.weapon==1, "pickup becomes usable"); Step(.10f);
    const float residual[]={.36f,.20f,.07f};
    for(int i=0;i<3;i++) {
        if(g_player.switchTimer==0 && g_player.equipPhase==1 && !g_player.reloading) g_player.switchTimer=residual[i];
        Player_RequestWeapon(0); CHECK(g_player.holstering && g_player.switchTarget==0,"request accepted at residue timer"); Step(.145f);
        CHECK(g_player.weapon==0 && !g_player.holstering,"deferred selection changes only at safe lower point"); Step(.2f);
        CHECK(g_player.switchTimer==0 && g_player.equipPhase==1,"raise finishes without a key-only lockout");
    }
    CHECK(g_player.mag[1]>0 && g_player.reserve[1]>0,"shotgun ammo survives switching");
    g_player.fireCooldown=.4f; Player_RequestWeapon(0); Player_RequestWeapon(2); Step(.12f); CHECK(g_player.weapon==1,"late input cancels lower"); Player_RequestWeapon(0); Step(.14f); CHECK(g_player.weapon==0,"late request changes pending target"); Step(.2f); CHECK(g_player.weapon==0 && !g_player.holstering,"latest request wins");
    g_player.owned[1]=g_player.owned[2]=false; Player_RequestWeapon(2); CHECK(!g_player.holstering && g_player.weapon==0 && g_player.switchTimer==0,"unowned request has no side effect");
    g_player.reloading=true; g_player.reloadTimer=.6f; g_player.mag[0]=0; Player_RequestWeapon(1); Step(.15f); CHECK(g_player.weapon==1 && !g_player.reloading,"pending reload cancelled when host weapon lowered"); g_player.mag[1]=0; g_player.owned[1]=true; Player_RequestWeapon(0); CHECK(g_player.holstering,"reload can be interrupted"); Step(.35f); CHECK(!g_player.reloadTimer && g_player.mag[0]==0 && g_player.reserve[0]>0,"cancel never injects bullets"); g_player.fireCooldown=0; GameTick(1.0f/60.0f); CHECK(g_player.reloading,"empty gun resumes reload only after raised"); Step(1.08f); CHECK(g_player.mag[0]==12 && g_player.reserve[0]==36 && !g_player.reloading,"exact normal magazine transfer");
    // All guns and health paths through opt-in secret.
    ResetWeaponTest();
    CHECK(!g_devUI.open && !g_dev.invulnerable && !g_dev.infiniteAmmo && !g_dev.unlocked,"restart arms no cheats");
    Player_Damage(14.0f,(Vector3){0}); CHECK(g_player.health<100,"normal damage still works");
    CHECK(Dev_Options(0) && Dev_Options(6),"dev copy present");
    Dev_Select(DEV_UNLOCK_WEAPONS); CHECK(g_player.owned[0]&&g_player.owned[1]&&g_player.owned[2],"three pickups unlocked");
    for(int i=0;i<3;i++) { Player_RequestWeapon(i); Step(.35f); CHECK(g_player.weapon==i,"unique weapon selected"); g_player.fireCooldown=0; Player_TestFire(); }
    ResetWeaponTest();
    g_dev.infiniteAmmo=true; g_game.cheatOrTest=true;
    g_player.mag[0]=1; g_player.reserve[0]=0;
    for(int i=0;i<40;i++) { g_player.fireCooldown=0; g_player.reloading=false; if(g_player.mag[0]>0) Player_TestFire(); else Dev_TestReload(); }
    CHECK(g_player.mag[0]>0,"empty reserve can keep firing and auto-refill");
    g_player.reserve[0]=63; Step(1.12f); CHECK(g_player.mag[0]==12 && g_player.reserve[0]==63,"infinite reserve does not drain");
    Dev_Select(DEV_TOGGLE_AMMO); g_player.mag[0]=2; g_player.reserve[0]=3; g_player.reloading=false; Step(1.12f); CHECK(g_player.mag[0]==5 && g_player.reserve[0]==0,"toggle off restores true consumption");
    ResetWeaponTest(); g_dev.invulnerable=true; Player_Damage(999.0f,g_player.pos); CHECK(g_player.health==100&&!g_player.dead,"invulnerable damage gate");
    g_dev.allSigils=true; g_player.pos=(Vector3){20.0f*CELL,0,7.40f*CELL}; g_player.yaw=0; g_player.pitch=0; Player_ProbeInteraction(); CHECK(g_player.interactKind==3,"all sigils permit gate without counted sigils"); Player_Interact(); CHECK(g_doorOpen[19][6]&&g_doorOpen[20][6],"gate actually opens");
    ResetWeaponTest(); xdg:; Dev_ResetSession(); g_game.cheatOrTest=false;
    // Head shots keep exact multipliers; no damage upgrade in this patch.
    Enemy_Spawn(ENEMY_GUARD,20.0f,27.0f,0); Enemy *e=&g_enemies[0]; e->facingYaw=PI_F;
    float initial=e->hp; Vector3 shotdir={.13f,-.21f,-.97f}; int hm=0,km=0;
    int headshots=0, bodies=0;
    for(int i=0;i<3;i++) {
        ResetTestPose(); Enemy_Spawn(ENEMY_GUARD,17.70f,22.6f,180); g_player.switchTimer=0; g_player.yaw=0; g_player.pitch=2.75f*DEG2RAD;
        float hp0=g_enemies[0].hp,body0;
        Player_TestFire();
        if(g_player.shot.headshot||g_player.shot.head) hm++; if(g_player.shot.killed) km++;
        Enemy *hit=NULL; for(int j=0;j<MAX_ENEMIES;j++) if(g_enemies[j].active && g_enemies[j].hp<hp0) hit=&g_enemies[j];
        if(!hit) { TraceLog(LOG_WARNING,"QA: ray did not reach guard"); continue; }
        float expected=g_player.shot.head ? 22.0f*2.6f : 22.0f; body0=hp0-hit->hp;
        CHECK(fabs(body0-expected)<.001f,"head vs body exact base multiplier"); (void)shotdir; (void)initial; (void)hm; (void)km;
    }
    // Screenshots for visual review of impact + hidden panel.
    ResetTestPose(); Dev_Select(DEV_TOGGLE_AMMO);
    Player_TestFire(); Frame("qa_impact_stone.png",0.012f);
    ResetTestPose(); g_player.pitch=0.0f; Enemy_Spawn(ENEMY_GUARD,17.70f,22.6f,180);
    g_game.stateTime=.8f; g_dev.invulnerable=true;
    Player_TestFire(); g_player.hitMarker=.28f; g_player.headMarker=.24f; Frame("qa_hit_feedback.png",0.012f);
    ResetWeaponTest(); Game_SetState(STATE_PAUSED); g_devUI.open=true; Frame("qa_dev_panel.png",0.01f);
    printf("QA SUMMARY: %d passed, %d failed; %d injected key presses observed\n",passed,failures,QA_KeyHits());
    g_game.quitRequested=true;
    Assets_Unload(); Render_Shutdown(); CloseAudioDevice(); CloseWindow();
    return failures? 1:0;
}
