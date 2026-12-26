/*
 * qa_isolated.c —— 退役的 QA 测试桩（仅保留一个空类型定义）。
 *
 * 历史背景：早期版本的自动化测试脚本曾临时放在 src/ 下（例如 qa_harness.c 等），
 * 后被移出仓库改为外部 harness（见 resources/DEVELOPMENT_NOTES.md）。
 * 但自动生成的 FPS.make 仍把这些 .c 列进了源文件列表，删掉文件会导致 Makefile
 * 找不到源文件而构建失败，因此保留同名空文件占位。
 * 正式游戏不会调用这里的任何内容，可以安全忽略。
 */
typedef int obsidian_qa_stub_qa_isolated;
