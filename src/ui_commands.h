// ============================================================================
//  ui_commands.h - 状态变更的唯一入口（命令层）。
//  界面层只把事件翻译成这里的调用，不直接改 g_roles / g.outW / g.roleIndex。
//  每个命令自己负责：clamp → 存盘 → 重合成 → 状态栏 → 重绘。
// ============================================================================
#pragma once
#include "core.h"

// ---- 模型读取（给绘制 / 输入层用）
RoleState& CurRole();
int  EffectiveAssetPx();                    // assetPx 为 0 时按「半画布」算出来的实际长边
std::wstring EditFieldText(int field);      // 数值框当前应显示的文本（1 画布 3 素材尺寸）
bool AppliedAllInvisible();                 // 只配了「忙碌」：应用后平常鼠标看不出变化

// ---- 画布 / 类型
void SetCanvasSizePx(int px);               // 唯一改 g.outW/outH 的地方（32–256，恒正方形）
void SetSliderStep(int step);               // 滑杆第 step 档（0 起）→ SetCanvasSizePx
void SelectRole(int index);
void Recompose();                           // 从 g_roles 重新合成 g_canvas（任何模型改动后调它）

// ---- 素材
void SetAssetUse(int use);                  // 0 背景 1 旁侧动画
void ToggleAnimInFront();                   // 层序：动画盖在箭头上 / 箭头在最上
void SetArrowSource(bool fromAsset);        // 箭头来源：内置 / 素材
void SetAssetPx(int px, const wchar_t* how);// px = 0 回自动（半画布）；8–512；how 写进状态栏说明
void SetAssetOffset(int dx, int dy);        // 拖动素材（clamp ±2×画布），拖动中不存盘
void EndSliderDrag();                       // 松手三件套：存盘 + 状态栏 + 重绘
void EndAssetResize();
void EndAssetDrag();
void ResetAssetPlacement();                 // 双击预览：位置归零 + 尺寸回自动
bool ResizeAssetTo(POINT pt);               // 四角拖到 pt：等比、只改长边、对角顶角固定
void LoadAssetFile(const std::wstring& path);// 拖入 / 对话框共用：解码 → 复制进 assets → 落位
void OpenAssetDialog();
void HandleDroppedFile(const std::wstring& path);
void ClearRoleAsset();                      // 「清除」：当前类型回未配置 + 系统光标恢复原样

// ---- 应用 / 恢复 / 清除
void CommandApplyAll();                     // 应用：写注册表 + SetSystemCursor 当场换
void CommandApplyWhole();                   // 整套应用：17 个类型同一套
void CommandRestoreDefault();               // 恢复默认：回到 backup 里的原方案
void CommandClearAll();                     // 整套清除：17 个类型全部回未配置

// ---- 动画时钟（绝对时间轴，帧号由 CanvasFrameAtElapsed 推）
void StartCanvasTimer();
void StopAssetTimer();
void OnAnimTick();

// ---- 杂项状态
void SetStatus(const std::wstring& text, bool error = false);
void SetUiTheme(bool dark);
void OpenAbout();
void CloseAbout();
void InitApplyProgress();                   // 把 p4 的应用进度挂到状态栏

// ---- 界面光标：装进系统成功的那只，用来当场证明「应用」生效了
void SetUiCursorFile(const std::wstring& path, bool force = false);
HCURSOR CurrentUiCursor();                // WM_SETCURSOR：预览四角给斜向双箭头，否则给当前类型的那只

void ReleaseCommandResources();           // WM_DESTROY：释放本模块的界面光标句柄
