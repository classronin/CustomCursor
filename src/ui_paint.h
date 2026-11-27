// ============================================================================
//  ui_paint.h - 整帧自绘与其自有的 GDI 资源（二维码 DIB、行图标缓存、双缓冲表面）。
// ============================================================================
#pragma once
#include "core.h"

void DrawFrame(HDC dc);                 // 一帧画完：标题栏 → 菜单 → 三栏 → 底栏 → 下拉 → 作者面板
void DrawCanvasPreview(HDC dc, const RECT& rc);   // 画布 + 棋盘格 + 素材框 + 热区；回填 g_previewX/Y/Zoom
void DrawAboutPanel(HDC dc);
void OnPaint(HWND hwnd);                // WM_PAINT：脏区只决定贴多少，绘制始终整帧
void ResetRoleIconCache();              // 系统光标换过之后，中栏行图标重取一次

void InitPaintHooks();                  // 把 g_cursorsChanged 挂到行图标缓存
HFONT AboutFont(HDC dc, int line);         // 作者面板标题字（按 AboutFontPx 建，DPI 变了重建）
int  AboutTextNaturalWidth(HDC dc, int line);  // 不补字距时的自然宽度（自检用）
void ReleasePaintResources();           // WM_DESTROY：释放本模块全部句柄
