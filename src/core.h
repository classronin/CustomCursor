// core.h - 公共契约：状态、主题、几何、绘制表面。所有翻译单元只经由此头交互。
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// WINVER 不定义的话，winuser.h 里 OCR_HAND / OCR_APPSTARTING / IDC_PIN 这些都会被条件编译屏蔽掉；
// OCR_* 整段还在 #ifdef OEMRESOURCE 里，不定义 OEMRESOURCE 就一个都看不到。
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef OEMRESOURCE
#define OEMRESOURCE
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdint>

static inline bool HitRect(const RECT& rc, POINT pt)
{
	return PtInRect(&rc, pt) != 0;
}

// ---------------------------------------------------------------- 角色表
struct CursorRole
{
	const wchar_t* regName;    // HKCU\Control Panel\Cursors 下的值名
	const wchar_t* label;      // 界面显示名
	int  hotspotAnchor;        // 热区锚点，9 宫格索引
	bool cold;                 // 冷门项，默认标注"未配置"
};

extern const CursorRole kRoles[];
extern const int kRoleCount;

// 合成后回填的「旁侧素材落点」（画布像素）：预览据此画素材边框
extern int g_assetBoxX, g_assetBoxY, g_assetBoxW, g_assetBoxH;
// 预览最近一次绘制的原点与倍数（屏幕像素）：四角缩放要拿屏幕点反算回画布坐标
extern int g_previewX, g_previewY;
extern double g_previewZoom;

// ---------------------------------------------------------------- 主题
struct Theme
{
	COLORREF bg;
	COLORREF panel;
	COLORREF panelAlt;
	COLORREF border;
	COLORREF borderSoft;
	COLORREF text;
	COLORREF textDim;
	COLORREF textFaint;
	COLORREF hover;
	COLORREF pressed;
	COLORREF accent;
	COLORREF accentHover;
	COLORREF accentPressed;
	COLORREF onAccent;
	COLORREF statusBg;
	COLORREF danger;
};

extern Theme g_theme;

// ---------------------------------------------------------------- 状态
struct AppState
{
	HWND hwnd = nullptr;
	HINSTANCE instance = nullptr;
	int  dpi = 96;
	int  scale = 100;
	bool dark = false;

	int  roleIndex = 0;
	bool roleConfigured[32] = {};
	int  outW = 256;
	int  outH = 256;
	int  systemCursorSize = 32;   // 注册表里的「请求档位」像素（界面滑杆用）
	int  effectiveCursorSize = 32; // 系统当前真正生效的 SM_CXCURSOR；画布必须跟它，否则会被缩放

	int  openMenu = -1;       // -1 关闭，0 文件，1 主题（下拉）
	int  hoverMenuTop = -1;
	int  hoverMenuItem = -1;
	int  hoverTitleBtn = 0;   // 1 最小化 3 关闭
	int  hoverBottomBtn = 0;  // 1 恢复默认 2 应用 3 关闭
	int  hoverRoleRow = -1;
	int  hoverEdit = 0;       // 1 画布 3 素材尺寸
	int  hoverUse = 0;        // 1 背景 2 旁侧动画
	int  hoverArrowBtn = 0;   // 1 内置 2 素材
	int  hoverClear = 0;
	int  hoverLayer = 0;   // 层序勾选
	int  hoverSysSize = 0; // 指针大小 ±
	int  hoverSlider = 0;  // 尺寸滑杆（1 = 悬停）
	int  editField = 0;       // 正在编辑：1 画布 3 素材尺寸
	std::wstring editBuffer;
	bool caretOn = true;      // 编辑框插入符闪烁相位（500ms 切换）
	int  editSelAnchor = 0;   // 选区锚点（字符下标，编辑框内）
	int  editSelCaret = 0;    // 选区活动端（=插入符位置）
	bool editDragging = false; // 正在按住拖选
	bool dragSlider = false;   // 正在拖 15 档尺寸滑杆
	bool dragAsset = false;   // 正在预览里按住拖动素材/动画
	int  dragAssetX = 0;
	int  dragAssetY = 0;
	int  dragOffsetX = 0;
	int  dragOffsetY = 0;
	int  dragResize = 0;         // 预览里正在拖四角：0 无，1..4 = 左上/右上/左下/右下
	int  dragResizeAnchorX = 0;  // 固定不动的那个角（画布坐标）
	int  dragResizeAnchorY = 0;
	int  dragResizeStartPx = 0;  // 按下时的素材长边像素

	bool startupApplied = false;   // 「应用」成功后为真、「恢复默认/整套清除」置假：决定启动项该留还是该剪
	bool showAbout = false;        // 作者面板：无按钮，点面板外收起

	bool dragTitle = false;
	POINT dragCursorPos = {};
	RECT  dragStartRect = {};

	bool dropHover = false;

	std::wstring status = L"拖入图片文件，或用「文件 → 打开」";
	bool statusError = false;
};

extern AppState g;

// ---------------------------------------------------------------- 素材
struct ImageFrame
{
	std::vector<uint8_t> bgra;   // 预乘 BGRA，自上而下，stride = width * 4
	int delayMs = 0;
};

struct ImageAsset
{
	int width = 0;
	int height = 0;
	std::vector<ImageFrame> frames;
	std::wstring fileName;
	std::wstring fullPath;

	bool valid() const { return width > 0 && height > 0 && !frames.empty(); }
	int FrameCount() const { return (int)frames.size(); }
};

extern ImageAsset g_asset;
extern int g_assetFrame;
extern int g_assetTimerMs;
extern std::wstring g_lastAssetCopyPath;

// ---------------------------------------------------------------- 每角色状态
const int kMaxRoles = 32;

struct RoleState
{
	std::wstring backgroundPath;   // 背景素材（assets 里的副本）
	std::wstring animationPath;    // 旁侧动画素材
	std::wstring arrowPath;        // 素材当箭头
	int  anchor = 5;
	int  offsetX = 0;
	int  offsetY = 0;
	int  assetPx = 0;              // 素材长边像素（绝对 px，0 = 自动 = min(原图长边, 画布短边/2)）
	int  assetScalePct = 100;      // 旧口径遗留（仅读旧 ini 时换算成 assetPx）
	int  scaleUnit = 0;            // 旧口径遗留
	int  gapPx = 8;                // 仅读写兼容：界面已删「距箭头」，合成固定用 8px 默认间距
	bool animInFront = true;       // 动画层盖在箭头上（箭头在背后），默认开
	int  shapePx = 32;             // 旧口径遗留（删掉 1–15 档后不再参与计算，仅保留读写）
	int  assetUse = 0;             // 0 背景  1 旁侧动画
	bool useAssetAsArrow = false;
	bool configured = false;
};

extern RoleState g_roles[kMaxRoles];
void SaveRoles();
void LoadRoles();

// ---------------------------------------------------------------- 合成结果
struct CanvasFrame
{
	std::vector<uint8_t> bgra;
	int delayMs = 20;
};

struct CanvasResult
{
	int width = 0;
	int height = 0;
	std::vector<CanvasFrame> frames;
	int hotspotX = 0;
	int hotspotY = 0;
	bool valid() const { return width > 0 && height > 0 && !frames.empty(); }
};

extern CanvasResult g_canvas;
extern int g_canvasFrame;

// 定时器 id：动画心跳（ui_commands）/ 插入符闪烁（ui_input）
const int kTimerAsset = 1;
const int kTimerCaret = 2;

bool ComposeCanvas(CanvasResult& out, std::wstring& error);
bool ComposeRoleForApply(int roleIndex, CanvasResult& out, std::wstring& error);
int CanvasFrameAtElapsed(int elapsedMs);   // 循环播放：elapsed 毫秒落在第几帧
bool ScaleAsset(const uint8_t* src, int srcW, int srcH, int dstW, int dstH, std::vector<uint8_t>& dst);   // 预览缩放用：放大最近邻 / 缩小面积平均

// ---------------------------------------------------------------- .ani 与系统光标
bool WriteAniFile(const CanvasResult& canvas, const std::wstring& path, std::wstring& error);
bool WriteCurFile(const CanvasResult& canvas, const std::wstring& path, std::wstring& error);
bool ApplyCurrentRole(std::wstring& error);
bool ApplyAllConfigured(std::wstring& error, int& appliedCount, int& liveCount);
// 整套一键应用：17 个类型统一「形态 32px + 当前动画」，动画仍按画布铺满
bool ApplyWholeSet(std::wstring& error, int& appliedCount, int& liveCount);

// 应用进度回调（界面层挂，自检程序不挂）
extern void (*g_applyProgress)(int done, int total, const wchar_t* label);
// 系统光标被换过（应用 / 恢复 / 清除）后的通知：绘制层挂上「行图标缓存作废」，命令层只管喊一声
extern void (*g_cursorsChanged)();

// 已生成并装进系统的那份 .ani/.cur，没有就是空串
std::wstring RoleCachePath(int roleIndex);

// 系统「鼠标指针大小」基准（32–256，1–15 档，步长 16）。改了它会立刻重算整个桌面指针尺寸。
int  PointerBaseSize();
bool SetPointerBaseSize(int pixels, std::wstring& error);
bool RestoreBackup(std::wstring& error);
bool RestoreRoleCursor(int roleIndex, std::wstring& error);   // 清某个类型时，把它恢复成应用前的系统光标
bool RestoreAllToSystemDefaults(std::wstring& error);         // 无备份也能恢复：删掉指向本程序的键 + 换回系统标准光标
void HealStaleCursors();                                      // 启动自愈：没配置但系统上还挂着我们的图，就恢复
bool OpenSystemCursorSizeSettings();                          // 打开 设置 → 辅助功能 → 鼠标指针大小（调档交给系统）
int  SystemCursorSizePx();                                    // 读系统当前指针像素尺寸：GetSystemMetricsForDpi(SM_CXCURSOR, GetDpiForSystem())
bool HasBackup();
void CaptureBackupIfNeeded();

// ---------------------------------------------------------------- 拖放
bool RegisterDropTarget(HWND hwnd);
void RevokeDropTarget();

// ---- 素材解码（p2）
bool LoadImageAsset(const std::wstring& path, std::wstring& error);
bool PickImageFile(HWND owner, std::wstring& path);

// ---------------------------------------------------------------- 平台
int S(int value);
void ApplyTheme();
void ApplyFonts();
void ReleaseFonts();              // WM_DESTROY
extern HFONT g_fontUI;
extern HFONT g_fontSmall;
extern HFONT g_fontBold;
extern HFONT g_fontTitle;

struct PaintSurface
{
	HDC dc = nullptr;
	HBITMAP bitmap = nullptr;
	HGDIOBJ oldBitmap = nullptr;
	int width = 0;
	int height = 0;
	RECT area = {};

	HDC Begin(HDC target, const RECT& rect);
	void End(HDC target);
	void Release();
};

// ---------------------------------------------------------------- 开机自动应用
// 登录时 Windows 会把光标按方案 + CursorBaseSize 重贴一遍（默认 32px），刚装的 256px 当场缩水，
// 所以必须登录后再装一次。形态：%APPDATA%\...\Startup\Custom Cursor.lnk → 本 exe --apply-silent。
extern const wchar_t* const kStartupArgument;   // L"--apply-silent"
std::wstring StartupShortcutPath();             // 空串 = 取不到「启动」文件夹
bool StartupEntryExists();
bool StartupEntryDisabled();                    // 任务管理器里被关掉：文件在、永不运行
bool ReadStartupEntry(std::wstring& target, std::wstring& args);   // 只读核对（uicheck 用）
bool EnsureStartupEntry(std::wstring& error);   // 差量：目标和参数都一致就不重写
bool RemoveStartupEntry(std::wstring& error);   // 删 .lnk + 清 StartupApproved 标记
void SyncStartupEntry();                        // 正常启动时按 g.startupApplied 校准
bool HasStartupArgument();                      // 命令行是否带 --apply-silent
std::wstring CurrentExePath();

std::wstring AppDataDirectory();
std::wstring AppConfigPath();
bool EnsureAppDirectories();
void LoadConfig();
void SaveConfig();

bool ComposeIcon(HICON& out, int size);   // 由合成管线提供，供窗口图标

// ---------------------------------------------------------------- GDI 基元（p1）
void Fill(HDC dc, const RECT& rc, COLORREF color);
void Frame(HDC dc, const RECT& rc, COLORREF color);
void Line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color);
void TextAt(HDC dc, const std::wstring& text, const RECT& rc, COLORREF color, HFONT font, UINT flags);
int  TextWidth(HDC dc, HFONT font, const std::wstring& text);   // GetTextExtentPoint32，自绘量宽
void DrawChecker(HDC dc, const RECT& rc, int cell, COLORREF a, COLORREF b);
void DrawDashedRect(HDC dc, const RECT& rc, COLORREF color);
void DrawArrowGlyph(HDC dc, const RECT& rc, COLORREF fill, COLORREF edge);
void Invalid(RECT rc);          // 让客户区某块失效（下一帧重画）

// 界面层入口在 ui_layout.h / ui_commands.h / ui_paint.h / ui_input.h，按需 include。
