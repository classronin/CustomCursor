// ============================================================================
//  ui_layout.h - 纯几何：矩形、命中区、滑杆数学、菜单文字量宽。
//  只读 g（roleIndex / 画布 / 拖拽状态），不写任何业务状态。
//  依赖方向：ui_input / ui_commands / ui_paint → ui_layout；ui_layout 不依赖它们。
// ============================================================================
#pragma once
#include "core.h"

// 固定尺寸（全部经 S() 走 DPI）
inline int TitleHeight() { return S(36); }
inline int MenuHeight() { return S(28); }
inline int BottomHeight() { return S(58); }
inline int PadSize() { return S(14); }
inline int GapSize() { return S(12); }
inline int StatusHeight() { return S(26); }

// 顶部菜单三项的名字与量宽缓存（kMenuNames 顺序 = MenuTopAt / openMenu 的下标）
extern const wchar_t* kMenuNames[3];
void InvalidateMenuMetrics();       // 字体重建 / DPI 变化后让菜单宽度重算

int  RoleRowHeight();
RECT ClientRect();
RECT TitleRect();
RECT TitleButtonRect(int id);       // 1 最小化、3 关闭
int  TitleButtonAt(POINT pt);
int  MenuTopLeft(int index);
RECT MenuTopRect(int index);
RECT MenuTopTextRect(int index);
int  MenuTopAt(POINT pt);
int  MenuDropItemCount(int menu);   // 0 文件 → 1 项，1 主题 → 2 项，2 作者 → 0（直接开面板）
RECT MenuDropRect();
RECT MenuItemRect(int item);
int  MenuItemAt(POINT pt);
RECT AboutPanelRect();
// 作者面板两行标题：每行文字从左到右正好铺满 S(200)（与二维码同宽）。
// 布局只认行高；字号 AboutFontPx 是绘制层选字号的起点，最终字距由绘制层均分余量补到 200。
inline int AboutLineHeight(int line) { return line == 0 ? S(52) : S(46); }
inline int AboutFontPx(int line)     { return line == 0 ? S(38) : S(33); }
inline int AboutContentWidth()       { return S(200); }
RECT AboutLineRect(int line);        // 0 = ClassRonin，1 = 请我喝杯咖啡

RECT ContentRect();
void ColumnWidths(int& left, int& middle, int& right);
RECT LeftPanelRect();
RECT PreviewRect();
double PreviewZoom(const RECT& rc); // 预览放大倍数，与 DrawCanvasPreview 同一公式（唯一一份）
int  AssetCornerAt(POINT pt);       // 预览四角：0..3，-1 不在角上
RECT StatusLineRect();
RECT MiddlePanelRect();
RECT RoleRowRect(int index);
int  RoleRowAt(POINT pt);
RECT RightPanelRect();

// 尺寸组：画布数值框 + 灰锁 + 15 档滑杆 + 「打开系统设置」蓝字
RECT SizeGroupRect();
RECT WidthEditRect();
int  EditAt(POINT pt);              // 1 画布 3 素材尺寸 0 无
RECT EditRectForField(int field);
int  EditIndexAtX(const RECT& rc, const std::wstring& text, int x);   // 字符边界命中
RECT SizeLockRect();
RECT SizeSliderRect();
RECT SizeSliderValueRect();
inline int SliderStepCount() { return 15; }
int  SliderSizeForStep(int step);   // 0 起：32 + 16·step
int  SliderStepForSize(int size);
int  SliderKnobX(const RECT& track, int step);
int  SliderStepAt(const RECT& track, int x);
RECT SystemSizeBtnRect();

// 用途 / 层序 / 素材尺寸 / 箭头来源 / 清除
RECT UseGroupRect();
RECT UseBgRect();
RECT UseAnimRect();
int  UseBtnAt(POINT pt);            // 1 背景 2 旁侧动画
RECT LayerCheckRect();
RECT ScaleGroupRect();
RECT ScaleEditRect();
RECT ArrowGroupRect();
RECT ArrowBuiltinRect();
RECT ArrowAssetRect();
int  ArrowBtnAt(POINT pt);          // 1 内置 2 素材
RECT ArrowPctMinusRect();
RECT ArrowPctPlusRect();
RECT ArrowPctValueRect();
RECT ClearAssetRect();
bool ClearBtnAt(POINT pt);

// 底栏按钮 id：1 恢复默认 2 应用 3 关闭 4 整套应用 5 整套清除；位置由 BottomButtonSlot 定（关闭钉最右）
RECT BottomRect();
RECT BottomButtonRect(int id);
int  BottomButtonAt(POINT pt);
