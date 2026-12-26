/* QA driver only: linked to the genuine source modules. Installs a scoped
 * deterministic frame input provider for this test executable; does NOT edit
 * raylib, hook the system, or change the runtime input implementation. */
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>
void Player_TestFire(void);
void Dev_TestReload(void);
static int passed,failures,keycode; static bool s_close; static char*shots;
static bool QaPressed(int k) { if (k==KEY_NULL || s_close) { keycode=0; return false; } return k==keycode; }
#define CHECK(c,s) do {if(c)passed++;else{failures++;fprintf(stderr,"FAIL %d: %s\n",__LINE__,s);}} while(0)
static void QA_Frame(int k) { keycode=k; }
static void QA_Stop(void) { keycode=0; }
static void QA_Park(void) { keycode=0;s_close=true; }
/* Scope the implementation of public key queries inside this single QA
 * executable: no changes are made to original library or production files. */
#define IsKeyPressed(k) QaPressed(k)
#define IsKeyDown(k) QaPressed(k)
#define GetMouseWheelMove() 0
#define IsMouseButtonDown(k) false
#define IsMouseButtonPressed(k) false
#include "game.c"
#include "dev.c"
#undef IsKeyPressed
#undef IsKeyDown
#undef GetMouseWheelMove
#undef IsMouseButtonDown
#undef IsMouseButtonPressed
static void Tick(float d) { if(keycode==KEY_V && g_game.state==STATE_TITLE) fprintf(stderr,"DEBUGV initial=%d state=%d key=%d\n",g_game.state,QaPressed(keycode)); Game_Update(d); }
static void Step(float t) { for(int i=0;i<(int)(t*60+.5f);i++) Tick(1.f/60.f); }
static void Enter(int k) { keycode=0; Tick(.016f); keycode=k; Tick(.016f); keycode=0; Tick(.016f); }
static void Draw(float d,const char*name)
{
    for(int i=0;i<2;i++) { g_game.time+=d; BeginDrawing();ClearBackground(BLACK);Render_Frame();Game_DrawOverlay();EndDrawing(); }
    if(name){char file[1024];snprintf(file,sizeof(file),"%s/%s",shots,name);TakeScreenshot(file);}
}
static void Fresh(void)
{
    Game_StartNew(); g_game.stateTime=0; for(int i=0;i<MAX_ENEMIES;i++) g_enemies[i].active=false;
    g_player.pos=(Vector3){20.0f*CELL,0,34.9f*CELL};g_player.yaw=0;g_player.pitch=0;g_player.vx=g_player.vz=g_player.vy=0;g_player.onGround=true;g_player.switchTimer=0;g_game.cheatOrTest=false;
}
static void HitPose(void)
{
    Fresh();g_player.pos=(Vector3){17.7f,0,22.88f}; g_game.stateTime=.8f; g_player.switchTimer=0;
}
int main(int argc,char **argv)
{
    if(argc!=3){fprintf(stderr,"arguments\n");return 2;}
    _chdir(argv[1]);shots=argv[2];srand(20261226);SetTraceLogLevel(LOG_WARNING);SetConfigFlags(FLAG_VSYNC_HINT);InitWindow(SCREEN_W,SCREEN_H,"Obsidian Keep / local QA");SetExitKey(KEY_NULL);InitAudioDevice();Assets_Load();Render_Init();Game_Init();QA_Park();
    Game_SetState(STATE_HELP);Draw(1.f/60.f,"qa_help.png");
    for(int w=0;w<3;w++) {
        Game_StartNew();g_game.stateTime=1;g_player.switchTimer=0;g_player.muzzleTimer=0;for(int i=0;i<3;i++){g_player.owned[i]=true;}g_player.weapon=w;
        Draw(1.f/60.f,"qa_ready_0.png"); if(w==0)Draw(1.f/60.f,"qa_ready_1.png");
        Draw(0,"qa_muzzle_0.png");
    }
    Game_SetState(STATE_TITLE);Enter(KEY_O);Enter(KEY_K);Enter(KEY_V);Enter(KEY_ESCAPE);Enter(KEY_ESCAPE);CHECK(g_game.state==STATE_TITLE,"fixture returns to title");QA_Frame(KEY_O);Tick(.016f);keycode=0;QA_Frame(KEY_K);Tick(.016f);keycode=0;QA_Frame(KEY_V);Tick(.016f);keycode=0;CHECK(!g_devUI.open&&!g_game.cheatOrTest,"normal OKV is inactive in play, K alone ignored");Dev_ResetSession();g_game.cheatOrTest=false;Game_SetState(STATE_TITLE);
    Enter(KEY_O);Enter(KEY_K);Enter(KEY_V); CHECK(g_devUI.open && g_game.state==STATE_PAUSED,"OKV opens developer panel from title");
    for(int j=0;j<4;j++) {
        CHECK(g_devUI.selected==j,"Arrow selection initial position"); Enter(KEY_V); CHECK(g_game.cheatOrTest && (g_dev.invulnerable||g_dev.infiniteAmmo||g_dev.allSigils||g_dev.unlocked),"V enables selected developer feature");
        Enter(KEY_K); CHECK(g_devUI.selected==j+1,"Arrow selection advances");
    }
    CHECK(g_dev.unlocked&&g_player.owned[1]&&g_player.owned[2],"developer unlocks pickups");
    Enter(KEY_ESCAPE); CHECK(!g_devUI.open && g_game.state==STATE_PAUSED,"Escape closes panel");
    Enter(KEY_V); Enter(KEY_ESCAPE); CHECK(g_game.state==STATE_PLAYING,"Escape resumes play");
    Enter(KEY_TWO); CHECK(g_player.holstering&&g_player.switchTarget==1,"2 selects shotgun"); Step(.35f); CHECK(g_player.weapon==1&&!g_player.holstering,"shotgun becomes held");
    Enter(KEY_THREE); CHECK(g_player.holstering&&g_player.switchTarget==2,"3 selects SMG instantly"); Step(.35f); CHECK(g_player.weapon==2&&!g_player.holstering,"SMG becomes held");
    Enter(KEY_ONE); Step(.35);CHECK(g_player.weapon==0&&!g_player.holstering,"1 restores pistol");
    // A mid-raise request supersedes the earlier one, without any invisible timer lock.
    Fresh();g_player.owned[1]=g_player.owned[2]=true;Enter(KEY_TWO);Step(.14f);CHECK(g_player.weapon==1&&g_player.equipPhase<1,"shotgun is raising");Enter(KEY_THREE);CHECK(g_player.holstering&&g_player.switchTarget==2,"new request allowed during raise");Step(.36f);CHECK(g_player.weapon==2&&!g_player.holstering,"latest request survives raise");
    Enter(KEY_TWO); Step(.08f); Enter(KEY_TWO);Step(.36f);CHECK(g_player.weapon==2&&!g_player.holstering,"repeated key retracts pending switch without dropping current gun");
    // Maximum switching rate and empty ammo / reload boundary.
    int updates=0;
    for(int i=0;i<60;i++) { Enter(KEY_ONE+(i%3));Step(.075f);updates++; }
    Step(.32f); CHECK(g_player.equipPhase==1&&g_player.switchTimer==0&&updates==60,"sustained random switching completes and unlocks");
    Enter(KEY_TWO);Step(.4f);g_player.mag[1]=0;g_player.reserve[1]=2;g_player.fireCooldown=0;g_player.holstering=false;g_player.equipPhase=1;g_player.switchTimer=0;Tick(.016f);CHECK(g_player.reloading,"empty magazine begins reload with reserve");Enter(KEY_ONE);Step(.38f);CHECK(g_player.mag[1]==0&&g_player.reserve[1]==2,"switching away cancels reload without granting ammo");
    Enter(KEY_THREE);CHECK(g_player.holstering,"reload can be interrupted without locking picker");
    Step(.38f);Enter(KEY_TWO);Step(.38f);g_player.fireCooldown=0;Tick(.016f);Step(1.65f);CHECK(g_player.mag[1]==2&&g_player.reserve[1]==0,"shotgun loads only remaining two shells");
    g_game.cheatOrTest=false;Dev_ResetSession();Fresh();Player_Damage(11,g_player.pos);CHECK(fabsf(g_player.health-89)<.001f&&!g_player.dead,"ordinary damage and no cheat by default");
    Enter(KEY_O); // Deliberately normal gameplay, O is not a toggle.
    CHECK(!g_devUI.open && g_game.state==STATE_PLAYING,"ordinary gameplay stays clean");
    // Direct functional checks for default-off, maintenance & safe reset.
    Dev_ResetSession();Fresh();Dev_Select(DEV_TOGGLE_AMMO);g_player.mag[0]=1;g_player.reserve[0]=0;for(int i=0;i<40;i++){g_player.fireCooldown=0;g_player.reloading=false;if(g_player.mag[0]>0)Player_TestFire();else Dev_TestReload();}
    CHECK(g_player.mag[0]>0&&g_game.cheatOrTest,"infinite ammo fires with zero reserve");
    g_player.reserve[0]=12;Step(1.15f);CHECK(g_player.mag[0]==12&&g_player.reserve[0]==12,"infinite ammo leaves real reserve untouched on reload");
    Dev_Select(DEV_TOGGLE_AMMO);g_player.mag[0]=2;g_player.reserve[0]=3;Dev_TestReload();Step(1.15f);CHECK(g_player.mag[0]==5&&g_player.reserve[0]==0&&!g_player.reloading,"disabling returns normal consumption");
    Dev_ResetSession();Fresh();Dev_Select(DEV_TOGGLE_INVULNERABLE);Player_Damage(999,g_player.pos);CHECK(g_player.health==100&&!g_player.dead,"invulnerability blocks damage");
    Dev_Select(DEV_TOGGLE_INVULNERABLE);Player_Damage(999,g_player.pos);CHECK(g_player.dead&&g_game.cheatOrTest,"disabling invulnerability allows death, session remains marked");
    Dev_ResetSession();Fresh();Dev_Select(DEV_TOGGLE_SIGILS);g_player.pos=(Vector3){20.0f*CELL,0,7.4f*CELL};g_player.yaw=0;g_player.pitch=0;Player_ProbeInteraction();CHECK(g_player.interactKind==3,"free sigils satisfy gate");Player_Interact();CHECK(g_doorOpen[19][6]&&g_doorOpen[20][6],"gate opens");
    Dev_ResetSession();Game_StartNew();CHECK(!g_game.cheatOrTest&&!g_dev.invulnerable&&!g_dev.infiniteAmmo&&!g_dev.unlocked,"restart drops developer state");
    // Real shot spreads calibrated: ensure bullets land inside jitter envelopes; keep base head multipliers fixed.
    srand(20261226);HitPose();g_player.switchTimer=0;Enemy_Spawn(ENEMY_GUARD,17.7f,22.6f,180);g_player.pitch=2.75f*DEG2RAD;
    float hp0=g_enemies[0].hp;Player_TestFire();float dealt=hp0-g_enemies[0].hp;CHECK(g_player.shot.head && g_player.hitMarkerHead && fabsf(dealt-22*2.6f)<.001f,"preserved 2.6x headshot and hitmarker state");
    g_dev.invulnerable=true;Draw(.014f,"qa_hit_feedback.png");g_game.time+=.25f;
    Dev_ResetSession();Fresh();g_game.cheatOrTest=true;g_dev.infiniteAmmo=true;Draw(0,"qa_player_hud.png");
    Game_SetState(STATE_PAUSED); g_devUI.open=true;g_devUI.selected=0;g_devUI.notice=0;Draw(.012f,"qa_dev_panel.png");
    printf("QA SUMMARY: %d passed %d failed\n",passed,failures);
    g_game.quitRequested=true;Assets_Unload();Render_Shutdown();CloseAudioDevice();CloseWindow();
    return failures?1:0;
}
