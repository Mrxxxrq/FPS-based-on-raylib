/*
 * assets3d.h —— 3D 模型资产导入接口（基于 resource_dir.h 的 resources/ 根目录约定）
 *
 * 后续版本将直接导入现成建模素材（推荐 glTF 2.0 的 .glb；raylib 6.5 也能读
 * .gltf / .obj / .iqm / .m3d / .vox）。本接口把“资源文件 → GPU Model → 摆放”的
 * 通用流程先搭好，当前不随仓库附带任何模型文件。
 *
 *  · 资产注册表：resources/defs/models.json（由 resources/game.json 的 "models" 指向）
 *  · 路径解析：默认当前工作目录已由 main.c 的 SetupPaths() 调用
 *    SearchAndSetResourceDir("resources") 切到 resources/；所有 file 字段都是
 *    相对该根目录的路径，接口拒绝绝对路径、盘符与 ".." 越界，并校验扩展名存在。
 *  · 懒加载：首次 Assets3D_Load / Assets3D_Draw 时才调用 raylib LoadModel()；
 *    启动时置 "preload": true 可提前加载并尽早暴露资源错误。
 *  · 使用入口：props.json 的原型可写 "model": "<模型 id>"，World_DrawProps 会用
 *    Assets3D_DrawById 渲染（碰撞与地面支撑仍由 Prop 的 solid/shape/size 负责）。
 *    也可以直接调用 Assets3D_Draw(id, position, yawDeg, scale, tint) 在任意位置绘制。
 *
 * 注意（当前阶段的边界）：导入模型暂由 raylib 自带材质 / 着色器渲染（不参与本项目的
 * 动态点光与法线贴图管线），它的碰撞也不是从网格自动生成，而是复用道具原型的
 * 盒体 / 圆柱近似。把导入模型的 PBR 材质接入世界光照与基于网格的碰撞（raylib
 * GetRayCollisionMesh）是接入真实素材时的下一步工作。
 */
#ifndef OBSIDIAN_ASSETS3D_H
#define OBSIDIAN_ASSETS3D_H

#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ASSETS3D_MAX_MODELS 64
#define ASSETS3D_PATH_MAX 192

typedef struct ModelAsset {
    char id[32];                     /* 在 models.json / props.json 中引用的 id */
    char file[ASSETS3D_PATH_MAX];    /* 相对 resources/ 的模型路径（正斜杠） */
    char format[8];                  /* 小写扩展名：glb / gltf / obj / iqm / m3d / vox */
    float importScale;               /* 导入缩放（models.json → scale） */
    Vector3 pivot;                   /* 模型局部坐标中对齐到摆放点的位置（米，缩放前） */
    bool preload;                    /* 启动清单时立即加载 */
    bool loaded;                     /* GPU Model 已加载 */
    bool failed;                     /* 最近一次校验 / 加载失败（error 有原因） */
    Model model;                     /* raylib Model（仅 loaded 时有效） */
    BoundingBox bounds;              /* 应用 importScale / pivot 后的本地包围盒 */
    char error[160];                 /* 最近一次失败原因；成功后清空 */
} ModelAsset;

/* 加载模型注册表（models.json）。会先卸载此前注册并加载的模型；失败/缺失返回 0（不致命）。
 * 当前工作目录不是 resources/ 时会尝试通过 resource_dir.h 的 SearchAndSetResourceDir("resources") 定位。 */
int Assets3D_LoadManifest(const char *manifestPath);
void Assets3D_Unload(void);

int Assets3D_Count(void);
int Assets3D_FindIndex(const char *id);
ModelAsset *Assets3D_Find(const char *id);
ModelAsset *Assets3D_At(int index);

/* 校验相对路径：非空、非绝对路径/盘符、无 ".." 段、扩展名受支持、文件存在于 resources/ 下。
 * 失败返回 false 并把原因写入 reason；用于在加载前给出清晰的诊断。 */
bool Assets3D_ValidatePath(const char *relativePath, char *reason, size_t reasonSize);

/* 懒加载指定 id 的模型；返回资产条目（loaded=true），失败返回 NULL 且 asset->error 有原因。 */
ModelAsset *Assets3D_Load(const char *id);

/* 以 position 为摆放点（模型 pivot 对齐到这里）绘制模型；内部会按需加载。 */
bool Assets3D_Draw(const char *id, Vector3 position, float yawDeg, float scale, Color tint);
bool Assets3D_DrawById(int index, Vector3 position, float yawDeg, float scale, Color tint);

/* 诊断信息：resources/ 根目录绝对路径；以及逗号分隔的支持格式列表。 */
const char *Assets3D_ResourceRoot(void);
const char *Assets3D_SupportedFormats(void);

#ifdef __cplusplus
}
#endif

#endif /* OBSIDIAN_ASSETS3D_H */
