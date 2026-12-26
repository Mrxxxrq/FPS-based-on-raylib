/* Test-only harness implementation. */
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <direct.h>
void QA_Park(void);
void QA_Frame(int key);
void QA_Stop(void);
void QA_Second(void);
void QA_Latest(void);
int QA_KeyHits(void);
void Player_TestFire(void);
void Dev_TestReload(void);
static int passed,failures; static char *shots;
#define CHECK(c,s) do { if(c){passed++;} else {failures++;fprintf(stderr,"FAIL %d: %s\n",__LINE__,s);} } while(0)
static void Tick(float dt) { g_game.time+=dt; g_game.stateTime+=dt; Dev_UpdateInput(g_game.state,dt); if(g_devUI.open) return; if(g_game.state==STATE_PLAYING){ g_game.playTime+=dt; Player_Update(dt); Enemy_UpdateAll(dt); FX_Update(dt); Pickup_UpdateAll(dt); if(g_player.dead) Game_SetState(STATE_DEAD); } }
static void Step(float t) { for(int i=0;i<(int)(t*60+0.5f);i++) Tick(1.f/60.f); }
static void Draw(float t,const char *name)
{
    for(int j=0;j<2;j++){g_game.time+=t;BeginDrawing();ClearBackground(BLACK);Render_Frame();Game_DrawOverlay();EndDrawing();}
    if(name){char q[1024];snprintf(q,sizeof(q),"%s/%s",shots,name);TakeScreenshot(q);}
}
void QA_check(void) { fprintf(stderr,"PROBE key=%d state=%d open=%d matched=%u gesture=%u\n",IsKeyPressed(KEY_K),g_game.state,g_devUI.open,g_devUI.matched,g_devUI.gesture); }
static void Enter(int key){ QA_Frame(key); g_game.time+=1.f/120.f; g_game.stateTime+=1.f/120.f; if(g_game.state==STATE_PLAYING) g_game.playTime+=1.f/120.f; if(g_game.state==STATE_PLAYING||g_game.state==STATE_PAUSED||g_game.state==STATE_TITLE) Dev_UpdateInput(g_game.state,1.f/120.f); if(g_devUI.open) return; if(g_game.state==STATE_PLAYING){ Player_Update(1.f/120.f); Enemy_UpdateAll(1.f/120.f); FX_Update(1.f/120.f); Pickup_UpdateAll(1.f/120.f); if(g_player.dead) Game_SetState(STATE_DEAD); } }
static void Release(void) { Enter(0); }
static void Fresh(void)
{
    Game_StartNew();g_game.stateTime=0;for(int i=0;i<MAX_ENEMIES;i++)g_enemies[i].active=false;
    g_player.pos=(Vector3){20*CELL,0,34.9f*CELL};g_player.yaw=0;g_player.pitch=0;g_player.vx=g_player.vz=g_player.vy=0;g_player.switchTimer=0;g_game.cheatOrTest=false;
}
static void ShotPose(void){
    Game_StartNew();g_game.stateTime=.8f;for(int i=0;i<MAX_ENEMIES;i++)g_enemies[i].active=false;
    g_player.pos=(Vector3){17.70f,0,22.88f};g_player.yaw=0;g_player.pitch=-.005f;g_player.vx=g_player.vz=g_player.vy=0;g_player.switchTimer=0;g_player.triggerLatched=false;
}
int main(int argc,char **argv)
{
    if(argc!=4){printf("QA [resources dir] [shot dir] [tests: ui|core]\n");return 2;}
    _chdir(argv[1]);shots=argv[3];srand(20261226);
    SetTraceLogLevel(LOG_WARNING);SetConfigFlags(FLAG_VSYNC_HINT);InitWindow(SCREEN_W,SCREEN_H,"Obsidian Keep / QA harness");SetExitKey(KEY_NULL);SetTargetFPS(60);InitAudioDevice();Assets_Load();Render_Init();Game_Init();
    if(!strcmp(argv[2],"ui")){
        Enter(KEY_K); Enter(KEY_K); Enter(KEY_K); fprintf(stderr,"KEY TEST: %d O=%d K=%d V=%d state=%d\n",IsKeyPressed(KEY_K),IsKeyPressed(KEY_O),IsKeyPressed(KEY_K),IsKeyPressed(KEY_V),g_game.state); CHECK(g_devUI.matched==1,"normal K ignored before secret");
        Enter(KEY_BACKSPACE); CHECK(g_devUI.matched==0,"unrelated key clears gesture");
        Enter(KEY_O);Release();Enter(KEY_K);Release();Enter(KEY_V);Release();
        CHECK(g_devUI.open && g_game.state==STATE_PAUSED,"OKV opens development panel on title");Release();
        for(int r=0;r<4;r++){
            CHECK(g_devUI.selected==r,"initial dev selection");Enter(KEY_V);Release();
            CHECK(g_game.cheatOrTest && (g_dev.invulnerable || g_dev.infiniteAmmo || g_dev.allSigils || g_dev.unlocked),"toggle by V");Enter(KEY_K);Release();
        }
        CHECK(g_dev.unlocked&&g_player.owned[1]&&g_player.owned[2],"all pickups granted");
        Enter(KEY_ESCAPE);Release(); CHECK(!g_devUI.open && g_game.state==STATE_PAUSED,"Esc returns to pause");
        Enter(KEY_ESCAPE);Release(); CHECK(g_game.state==STATE_PLAYING,"Esc resumes play");
        Enter(KEY_TWO);Release(); CHECK(g_player.holstering&&g_player.switchTarget==1,"2 chooses shotgun");Step(.35);
        CHECK(g_player.weapon==1&&!g_player.holstering,"shotgun held after raise");Enter(KEY_THREE);Release();CHECK(g_player.holstering&&g_player.switchTarget==2,"3 switches immediately after prior switch");Step(.35);CHECK(g_player.weapon==2&&!g_player.holstering,"SMG held");Enter(KEY_ONE);Release();Step(.35);CHECK(g_player.weapon==0&&!g_player.holstering,"pistol selected again");
        QA_Park();Game_SetState(STATE_PAUSED);g_devUI.open=true;g_devUI.selected=3;g_devUI.notice=0;Draw(0,"qa_dev_panel.png");
        printf("QA UI: %d passed %d failed, %d key hits\n",passed,failures,QA_KeyHits());
    } else {
        QA_Park();Game_SetState(STATE_TITLE);Draw(1.f/60,"qa_title.png");
    }
    return failures?1:0;
}
