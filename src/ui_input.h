// ============================================================================
//  ui_input.h - 事件层：把 WM_* 翻译成 ui_commands 的调用；只拥有纯输入态
// （悬停、插入符、拖拽中间量）。不直接改模型。
// ============================================================================
#pragma once
#include "core.h"

void OnMouseMove(POINT pt);
int  UpdateHover(POINT pt, RECT* dirty, int maxCount);   // hover 命中 + 失效表（≥1 块 = 有变化）
void OnLButtonDown(POINT pt);
void OnLButtonUp(POINT pt);
void OnLButtonDblClk(POINT pt);
void OnMouseWheel(POINT pt, int delta);
bool OnKeyDown(WPARAM key, LPARAM lp);
void OnChar(wchar_t ch);
void CommitEdit();                      // 结束数值框编辑（有内容就套用，空 = 回自动/不动）
void OnDpiChanged(HWND hwnd, int dpi);
void StopCaretBlink();                   // 外部（如拖放落地）要结束编辑时用
