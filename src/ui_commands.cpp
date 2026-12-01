// ui_commands.cpp - 状态变更的唯一入口（命令层）。
// 每个命令自己负责：clamp → 存盘 → 重合成 → 状态栏 → 重绘。
// 界面层（ui_input）只调这里的函数，不直接改 g_roles / g.outW / g.roleIndex。
// 依赖方向：ui_commands → p1–p4（平台/解码/合成/ANI）；不依赖 ui_input / ui_paint。
#include "core.h"
#include "ui_layout.h"
#include "ui_commands.h"
#include <cmath>

void (*g_cursorsChanged)() = nullptr;

// ---------------------------------------------------------------- 模型读取

RoleState& CurRole()
{
	if (g.roleIndex < 0 || g.roleIndex >= kMaxRoles) g.roleIndex = 0;
	return g_roles[g.roleIndex];
}

// 素材尺寸「自动」时的实际像素数：原图长边与半画布取小。滚轮、进编辑框、合成都用这同一份，
// 绝不出现「框里写 128、画面是 64」这种对不上的情况。
int EffectiveAssetPx()
{
	RoleState& role = CurRole();
	if (role.assetPx > 0) return role.assetPx;
	int half = (g.outW < g.outH ? g.outW : g.outH) / 2;
	if (half < 8) half = 8;
	int srcLong = 0;
	if (g_asset.valid()) srcLong = g_asset.width > g_asset.height ? g_asset.width : g_asset.height;
	return (srcLong > 0 && srcLong < half) ? srcLong : half;
}

// 进编辑框时预填的文本：单击就能直接改，不用先清空
std::wstring EditFieldText(int field)
{
	if (field == 3) return std::to_wstring(EffectiveAssetPx());
	return std::to_wstring(g.outW);
}

// 只配了「忙碌」（AppStarting）时，应用完平常鼠标不会有任何变化 —— 得把话说清楚
bool AppliedAllInvisible()
{
	bool any = false;
	for (int i = 0; i < kRoleCount; i++)
	{
		if (!g_roles[i].configured) continue;
		if (std::wstring(kRoles[i].regName) != L"AppStarting") return false;
		any = true;
	}
	return any;
}

// ---------------------------------------------------------------- 状态栏 / 主题 / 作者面板

void SetStatus(const std::wstring& text, bool error)
{
	g.status = text;
	g.statusError = error;
	Invalid(StatusLineRect());
}

void SetUiTheme(bool dark)
{
	g.dark = dark;
	ApplyTheme();
	SaveConfig();
	InvalidateMenuMetrics();      // 主题表换了，菜单量宽缓存作废
	InvalidateRect(g.hwnd, nullptr, FALSE);
	SetStatus(dark ? L"界面主题：深色" : L"界面主题：浅色");
}

void OpenAbout()
{
	g.openMenu = -1;
	g.showAbout = true;
	Invalid(ClientRect());
}

void CloseAbout()
{
	if (!g.showAbout) return;
	g.showAbout = false;
	Invalid(ClientRect());
}

// ---------------------------------------------------------------- 画布 / 类型

void Recompose()
{
	StopAssetTimer();
	std::wstring error;
	CanvasResult result;
	if (!ComposeCanvas(result, error))
	{
		g_canvas = CanvasResult();
		g_canvasFrame = 0;
		SetStatus(L"合成失败：" + error, true);
		Invalid(ClientRect());
		return;
	}
	g_canvas = result;
	StartCanvasTimer();
	Invalid(ClientRect());
}

// 画布恒为正方形（系统光标只认方图）。这是唯一改 g.outW/outH 的地方。
void SetCanvasSizePx(int px)
{
	if (px < 32) px = 32;
	if (px > 256) px = 256;
	if (px == g.outW && px == g.outH) return;
	g.outW = g.outH = px;
	SaveConfig();
	Recompose();
	// 画布就是画布：桌面按我们画的像素贴，系统不缩放；箭头恒为 1 档 12×20
	SetStatus(L"画布 " + std::to_wstring(px) + L"px（箭头恒为 12×20px）");
	Invalid(ClientRect());
}

void SetSliderStep(int step)
{
	if (step < 0) step = 0;
	if (step >= SliderStepCount()) step = SliderStepCount() - 1;
	int size = SliderSizeForStep(step);
	SetCanvasSizePx(size);
	SetStatus(L"指针 " + std::to_wstring(step + 1) + L" 档 · " + std::to_wstring(size) + L"px（桌面按这个像素贴，系统不缩放）");
}

void SelectRole(int index)
{
	if (index < 0 || index >= kRoleCount) return;
	if (index == g.roleIndex) return;
	g.roleIndex = index;
	SaveConfig();
	Recompose();
	// 切到哪个类型，窗口里就显示那个类型已经装进系统的样子
	SetUiCursorFile(RoleCachePath(index));
}

// ---------------------------------------------------------------- 素材

// how 写进状态栏，告诉用户这次尺寸是从哪来的（编辑框 / 滚轮 / 四角拖）
static void SetAssetPxInternal(int px, const wchar_t* how)
{
	RoleState& role = CurRole();
	role.assetPx = px;
	SaveRoles();
	Recompose();
	int shortSide = g.outW < g.outH ? g.outW : g.outH;
	std::wstring text = L"素材尺寸 " + std::to_wstring(EffectiveAssetPx()) + L"px（长边绝对像素";
	if (how && *how) text += L"，" + std::wstring(how);
	text += L"）";
	if (EffectiveAssetPx() > shortSide) text += L"——超过画布的部分会被裁掉";
	SetStatus(text);
	Invalid(ClientRect());
}

void SetAssetPx(int px, const wchar_t* how)
{
	if (px < 0) px = 0;                 // 0 = 自动
	else if (px < 8) px = 8;
	else if (px > 512) px = 512;
	SetAssetPxInternal(px, how);
}

void SetAssetUse(int use)              // 0 背景 1 旁侧动画
{
	RoleState& role = CurRole();
	if (role.assetUse == use) return;
	role.assetUse = use;
	SaveRoles();
	Recompose();
}

void ToggleAnimInFront()
{
	RoleState& role = CurRole();
	role.animInFront = !role.animInFront;
	SaveRoles();
	Recompose();
	SetStatus(role.animInFront ? L"动画盖在箭头上（箭头在背后）" : L"箭头在最上层，动画压在它下面");
}

void SetArrowSource(bool fromAsset)    // true = 用素材当箭头
{
	RoleState& role = CurRole();
	if (role.useAssetAsArrow == fromAsset) return;
	role.useAssetAsArrow = fromAsset;
	SaveRoles();
	Recompose();
}

// 拖动中每帧调用：只改 offset 并重合成，不存盘（松手由调用方 SaveRoles）
void SetAssetOffset(int dx, int dy)
{
	RoleState& role = CurRole();
	int limit = (g.outW > 0 ? g.outW : 64) * 2;   // 允许拖出画布：超出部分会被裁掉，这就是截断
	if (dx < -limit) dx = -limit;
	if (dx > limit) dx = limit;
	if (dy < -limit) dy = -limit;
	if (dy > limit) dy = limit;
	role.offsetX = dx;
	role.offsetY = dy;
	Recompose();
	SetStatus(L"素材偏移 (" + std::to_wstring(dx) + L", " + std::to_wstring(dy) + L")px，超出画布的部分会被裁掉；松手保存");
	Invalid(ClientRect());
}

// 三种拖动的「松手」：存盘 + 状态栏都在这里，输入层只负责清拖动标志和 ReleaseCapture。
void EndSliderDrag()
{
	SaveConfig();
	Invalid(ClientRect());
}

void EndAssetResize()
{
	SaveRoles();
	RoleState& role = CurRole();
	SetStatus(L"素材尺寸 " + std::to_wstring(role.assetPx > 0 ? role.assetPx : EffectiveAssetPx())
		+ L"px 已保存（位置 " + std::to_wstring(role.offsetX) + L", " + std::to_wstring(role.offsetY)
		+ L"）；双击预览可回自动尺寸");
	Invalid(ClientRect());
}

void EndAssetDrag()
{
	SaveRoles();
	RoleState& role = CurRole();
	SetStatus(L"素材位置 (" + std::to_wstring(role.offsetX) + L", " + std::to_wstring(role.offsetY)
		+ L")px 已保存；素材 " + std::to_wstring(EffectiveAssetPx()) + L"px");
	Invalid(ClientRect());
	// 完全移出画布时画面就是空的，必须直说是「裁断」而不是「没显示」
	if (g_canvas.valid() && !g_canvas.frames.empty())
	{
		int n = 0;
		for (size_t p = 3; p < g_canvas.frames[0].bgra.size(); p += 4)
			if (g_canvas.frames[0].bgra[p]) n++;
		if (n == 0)
			SetStatus(L"素材已完全移出画布（被裁断了）：双击预览可复位位置", true);
	}
}

void ResetAssetPlacement()
{
	RoleState& role = CurRole();
	role.offsetX = 0;
	role.offsetY = 0;
	role.assetPx = 0;
	SaveRoles();
	Recompose();
	SetStatus(L"素材已复位：位置 (0, 0)、尺寸回自动（半画布）");
	Invalid(ClientRect());
}

// 拖四角到 pt：等比、只改长边像素、对角顶角固定。
// 分离成函数是为了 uicheck 能直接喂坐标做自检（GetKeyState 在工具里伪造不了）。
bool ResizeAssetTo(POINT pt)
{
	if (!g.dragResize || g_previewZoom <= 0.0) return false;
	double z = g_previewZoom;
	double cx = ((double)pt.x - (double)g_previewX) / z;
	double cy = ((double)pt.y - (double)g_previewY) / z;
	double dx = cx - (double)g.dragResizeAnchorX;
	double dy = cy - (double)g.dragResizeAnchorY;
	double side = fabs(dx) > fabs(dy) ? fabs(dx) : fabs(dy);
	int shortSide = g.outW < g.outH ? g.outW : g.outH;
	int maxPx = shortSide > 512 ? 512 : shortSide;
	int px = (int)(side + 0.5);
	if (px < 8) px = 8;
	if (px > maxPx) px = maxPx;

	RoleState& role = CurRole();
	role.assetPx = px;
	Recompose();
	// 把「固定角」钉回去：合成按 anchor+offset 摆位，缩放后必须补回差值，
	// 否则素材会整体朝一侧漂——这是拖角最容易被当成 bug 的地方。
	int wantRight = (g.dragResize % 2 == 1);   // 1/3 = 从左上/左下拖 → 右边固定
	int wantBottom = (g.dragResize <= 2);      // 1/2 = 从上边拖 → 下边固定
	int fx = wantRight ? g_assetBoxX + g_assetBoxW : g_assetBoxX;
	int fy = wantBottom ? g_assetBoxY + g_assetBoxH : g_assetBoxY;
	role.offsetX += g.dragResizeAnchorX - fx;
	role.offsetY += g.dragResizeAnchorY - fy;
	Recompose();
	SetStatus(L"素材尺寸 " + std::to_wstring(px) + L"px（四角等比缩放）");
	Invalid(ClientRect());
	return true;
}

// 旁侧动画首次落位：长边默认半画布，贴到右下角 —— 与系统自带 aero_working 的构图一致。
// 画布本身不在这里改尺寸：Windows 按 SM_CXCURSOR 渲染，改画布不会让指针变大。
static void FitCanvasForAnimation(RoleState& role, const ImageAsset& asset)
{
	if (role.assetUse != 1 || !asset.valid()) return;
	int half = (g.outW < g.outH ? g.outW : g.outH) / 2;
	if (half < 8) half = 8;
	int srcLong = asset.width > asset.height ? asset.width : asset.height;
	role.assetPx = (srcLong > 0 && srcLong < half) ? srcLong : half;   // 换新素材默认半画布
	role.anchor = 8;                    // 右下，压住箭头尾部那块空白
}

static void AssignAssetToRole(const std::wstring& copyPath)
{
	if (copyPath.empty())
	{
		SetStatus(L"素材副本写入失败（CustomCursorData\\assets 不可写）", true);
		return;
	}
	RoleState& role = CurRole();
	std::wstring assetName = g_asset.fileName;
	if (role.useAssetAsArrow)
	{
		role.arrowPath = copyPath;
	}
	else if (g_asset.frames.size() > 1)
	{
		// 动态素材一律落在箭头旁
		role.assetUse = 1;
		role.animationPath = copyPath;
		FitCanvasForAnimation(role, g_asset);
	}
	else if (role.assetUse == 1)
	{
		role.animationPath = copyPath;
		FitCanvasForAnimation(role, g_asset);
	}
	else
	{
		role.backgroundPath = copyPath;
	}
	role.configured = true;
	// 换了素材就必须重新落位：旧素材的偏移会把新素材整个推到画布外（看起来就是「换了也没显示」）
	role.offsetX = 0;
	role.offsetY = 0;
	SaveRoles();
	Recompose();

	std::wstring slotName = role.useAssetAsArrow ? L"箭头素材" : (role.assetUse == 0 ? L"背景" : L"旁侧动画");
	SetStatus(std::wstring(kRoles[g.roleIndex].label) + L" · " + slotName + L" ← " + assetName, false);
	Invalid(ClientRect());
}

void LoadAssetFile(const std::wstring& path)
{
	if (path.empty()) return;
	StopAssetTimer();
	std::wstring error;
	g_lastAssetCopyPath.clear();
	if (!LoadImageAsset(path, error))
	{
		SetStatus(L"载入失败：" + error, true);
		Invalid(ClientRect());
		return;
	}
	AssignAssetToRole(g_lastAssetCopyPath);
}

void OpenAssetDialog()
{
	if (!g.hwnd) return;
	std::wstring path;
	if (!PickImageFile(g.hwnd, path)) return;
	LoadAssetFile(path);
}

void HandleDroppedFile(const std::wstring& path)
{
	LoadAssetFile(path);
}

// 「清除」当前类型：内存 + roles.ini 回未配置，并把装进系统的那只换回原样
void ClearRoleAsset()
{
	int index = g.roleIndex;
	CurRole() = RoleState();
	SaveRoles();
	Recompose();
	// 只清内存/ini 不够：桌面那张图是装进系统里的，必须把它换回原始光标，否则「清了猪头还在」
	std::wstring error;
	bool restored = RestoreRoleCursor(index, error);
	if (g_cursorsChanged) g_cursorsChanged();
	SetUiCursorFile(std::wstring());     // 窗口自己的光标也回到系统默认
	std::wstring label = kRoles[index].label;
	if (restored)
		SetStatus(L"已清除 " + label + L" 的素材与配置，系统光标已恢复原样");
	else
		SetStatus(L"已清除 " + label + L" 的素材与配置；系统光标恢复失败：" + error, true);
	Invalid(ClientRect());
}

// ---------------------------------------------------------------- 应用 / 恢复 / 清除

void CommandApplyAll()
{
	std::wstring error;
	int applied = 0, live = 0;
	if (!ApplyAllConfigured(error, applied, live))
	{
		SetStatus(L"应用失败：" + error, true);
		Invalid(ClientRect());
		return;
	}
	std::wstring text = L"已应用 " + std::to_wstring(applied) + L" 个类型";
	if (live < applied)
		text += L"，其中 " + std::to_wstring(live) + L" 个当场生效，其余下次登录生效";
	else if (AppliedAllInvisible())
		text += L"（「忙碌」只在程序启动/忙碌时显示，平常鼠标要改请配「箭头」）";
	else
		text += L"，鼠标已换成新光标";

	// 光标装成功之后才动启动项：装失败就一个字节都不写，免得「每次开机都在装一套失败的东西」
	std::wstring linkError;
	g.startupApplied = true;
	bool linkOk = EnsureStartupEntry(linkError);
	SaveConfig();
	if (linkOk) text += L"；已加入开机自动应用";
	else text += L"；开机启动项写入失败：" + linkError;

	SetStatus(text, !linkOk);
	if (g_cursorsChanged) g_cursorsChanged();
	SetUiCursorFile(RoleCachePath(g.roleIndex));    // 窗口里直接换，省得你去桌面上找证据
	Invalid(ClientRect());
}

// 整套一键应用：17 个类型一次写成「1 档形态 + 当前动画」，整组视觉统一
void CommandApplyWhole()
{
	std::wstring error;
	int applied = 0, live = 0;
	bool ok = ApplyWholeSet(error, applied, live);
	SaveRoles();
	Recompose();
	SetUiCursorFile(RoleCachePath(g.roleIndex), true);
	if (g_cursorsChanged) g_cursorsChanged();

	std::wstring linkError;
	bool linkOk = true;
	if (ok)
	{
		g.startupApplied = true;
		linkOk = EnsureStartupEntry(linkError);
	}
	SaveConfig();

	if (ok)
	{
		std::wstring text = L"整套已应用：" + std::to_wstring(applied) + L" 个类型写入，"
			+ std::to_wstring(live) + L" 个当场生效（形态锁 1 档，动画按画布）";
		if (linkOk) text += L"；已加入开机自动应用";
		else text += L"；开机启动项写入失败：" + linkError;
		SetStatus(text, !linkOk);
	}
	else
		SetStatus(error.empty() ? L"整套应用失败" : error, true);
	Invalid(ClientRect());
}

void CommandRestoreDefault()
{
	// 顺序：先撤启动项，再还原光标。还原到一半失败时启动项绝不能还活着，否则下次登录又把光标装回来。
	// 真删不掉也不慌：静默启动读到 startup=0 会自己把启动项剪掉，那是第二道保险。
	g.startupApplied = false;
	std::wstring linkError;
	bool linkOk = RemoveStartupEntry(linkError);
	SaveConfig();

	std::wstring error;
	if (RestoreBackup(error))
	{
		std::wstring text = L"已恢复应用前的光标方案";
		if (!linkOk) text += L"；启动项删除失败（" + linkError + L"），下次登录会自行剪掉";
		SetStatus(text, !linkOk);
	}
	else SetStatus(L"恢复默认失败：" + error, true);
	SetUiCursorFile(std::wstring());
	if (g_cursorsChanged) g_cursorsChanged();
	Invalid(ClientRect());
}

// 整套清除 = 17 次「清除该类型素材」合并成一次：内存 + roles.ini + cache + 系统里已装的活光标，
// 四处一起清，清完等于「一个类型都没配置」，桌面回到 Windows 标准光标。
// 与「恢复默认」的分工：那个是从 backup\scheme.txt 还原你机器原来的方案（含第三方光标）；
// 这个是什么都不要。备份文件不动，事后按「恢复默认」仍能找回原方案。
void CommandClearAll()
{
	StopAssetTimer();
	for (int i = 0; i < kRoleCount; i++) g_roles[i] = RoleState();
	g.roleIndex = 0;
	g_canvasFrame = 0;
	SaveRoles();
	// 整套清除 = 系统里一个我们的光标都不剩，启动项也必须走（判据只有一条：还剩不剩我们的光标）
	g.startupApplied = false;
	std::wstring linkError;
	bool linkOk = RemoveStartupEntry(linkError);
	SaveConfig();
	std::wstring error;
	bool ok = RestoreAllToSystemDefaults(error);
	if (g_cursorsChanged) g_cursorsChanged();
	SetUiCursorFile(std::wstring());
	Recompose();
	if (ok)
	{
		std::wstring text = L"整套已清除：17 个类型全部回到未配置，系统光标已恢复标准";
		if (!linkOk) text += L"；启动项删除失败（" + linkError + L"），下次登录会自行剪掉";
		SetStatus(text, !linkOk);
	}
	else
		SetStatus(error.empty() ? L"整套已清除，但系统光标恢复失败" : error, true);
	Invalid(ClientRect());
}

// ---------------------------------------------------------------- 动画时钟
// 预览走绝对时间轴，不按「每帧一个 SetTimer」推进：WM_TIMER 的实际间隔被系统时钟粒度拉长
// （要 40ms 常给 47~55ms），逐帧重设 timer 会把这个误差一路累积，越播越慢。
// 这里只在启动时算总时长，之后每次 tick 用 elapsed % 总时长 求帧号（CanvasFrameAtElapsed，在 p3）。
// 心跳用 10ms（浏览器一帧的检查频率量级），帧号没变就不重绘。
static int s_cycleMs = 0;
static unsigned long long s_cycleStart = 0;

static int FrameDelayClamped(const CanvasFrame& frame)
{
	int delay = frame.delayMs;
	if (delay < 1) delay = 1;
	if (delay > 1000) delay = 1000;
	return delay;
}

void StopAssetTimer()
{
	if (g.hwnd) KillTimer(g.hwnd, kTimerAsset);
	g_assetTimerMs = 0;
	s_cycleMs = 0;
}

void StartCanvasTimer()
{
	StopAssetTimer();
	if (!g.hwnd || !g_canvas.valid()) return;
	if (g_canvas.frames.size() <= 1) return;

	int total = 0;
	for (size_t i = 0; i < g_canvas.frames.size(); i++) total += FrameDelayClamped(g_canvas.frames[i]);
	if (total <= 0) return;

	s_cycleMs = total;
	g_canvasFrame = 0;
	g_assetTimerMs = 10;
	s_cycleStart = GetTickCount64();
	SetTimer(g.hwnd, kTimerAsset, (UINT)g_assetTimerMs, nullptr);
}

void OnAnimTick()
{
	if (!g_canvas.valid() || g_canvas.frames.size() <= 1 || s_cycleMs <= 0)
	{
		StopAssetTimer();
		return;
	}
	unsigned long long elapsed = GetTickCount64() - s_cycleStart;
	int t = (int)(elapsed % (unsigned long long)s_cycleMs);
	int frame = CanvasFrameAtElapsed(t);
	if (frame != g_canvasFrame)
	{
		g_canvasFrame = frame;
		Invalid(PreviewRect());
	}

	// 心跳按「离下一帧还有多久」重设，别固定 10ms 空转：1000ms 一帧的素材没必要每秒醒 100 次。
	// 时间基准始终是 s_cycleStart，timer 设早了设晚了都不会累积成「越播越慢」。
	int acc = 0;
	int wait = 100;
	for (size_t i = 0; i < g_canvas.frames.size(); i++)
	{
		acc += FrameDelayClamped(g_canvas.frames[i]);
		if (t < acc) { wait = acc - t; break; }
	}
	if (wait < 2) wait = 2;
	if (wait > 250) wait = 250;
	if (wait != g_assetTimerMs && g.hwnd)
	{
		g_assetTimerMs = wait;
		SetTimer(g.hwnd, kTimerAsset, (UINT)wait, nullptr);
	}
}

// ---------------------------------------------------------------- 应用进度

// 应用过程里的进度：写状态栏并立刻把这一帧画出来，否则同步循环期间窗口像死了一样（点 X 没反应）
static void ApplyProgressToStatus(int done, int total, const wchar_t* label)
{
	SetStatus(L"正在应用 " + std::to_wstring(done) + L"/" + std::to_wstring(total)
		+ L"：" + (label ? label : L""));
	if (g.hwnd) UpdateWindow(g.hwnd);
}

void InitApplyProgress()
{
	g_applyProgress = ApplyProgressToStatus;
}

// ---------------------------------------------------------------- 界面光标
// 装进系统成功的那只光标的私有副本（LR_LOADFROMFILE 得到的是私有句柄，退出时 DestroyCursor）。
static HCURSOR s_uiCursor = nullptr;
static std::wstring s_uiCursorPath;


void SetUiCursorFile(const std::wstring& path, bool force)
{
	bool same = !force && (path == s_uiCursorPath) && (s_uiCursor || path.empty());
	s_uiCursorPath = path;
	if (!same)
	{
		if (s_uiCursor) { DestroyCursor(s_uiCursor); s_uiCursor = nullptr; }
		if (!path.empty())
		{
			// LR_LOADFROMFILE 拿到的是一份私有副本，.ani 也能装（窗口里就能看到动画在跑）。
			// 不能带 LR_DEFAULTSIZE：那会按 SM_CXCURSOR 缩放，和桌面上 1:1 的那只尺寸不一致。
			s_uiCursor = (HCURSOR)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
		}
	}
	SetCursor(s_uiCursor ? s_uiCursor : LoadCursorW(nullptr, IDC_ARROW));
}

HCURSOR CurrentUiCursor()
{
	// 预览四角给斜向双箭头：手感上先告诉玩家「这里能拉」，不用他试
	POINT cp = {};
	GetCursorPos(&cp);
	ScreenToClient(g.hwnd, &cp);
	if (g.openMenu < 0 && g_canvas.valid() && HitRect(PreviewRect(), cp))
	{
		if (g.dragResize)
			return LoadCursorW(nullptr, (g.dragResize == 1 || g.dragResize == 4) ? IDC_SIZENWSE : IDC_SIZENESW);
		int corner = AssetCornerAt(cp);
		if (corner >= 0)
			return LoadCursorW(nullptr, (corner == 0 || corner == 3) ? IDC_SIZENWSE : IDC_SIZENESW);
	}
	if (s_uiCursor) return s_uiCursor;
	return LoadCursorW(nullptr, IDC_ARROW);
}

// WM_DESTROY 时由 p7 调：只释放本模块自己 Create 的东西（界面光标）。字体在 p1，绘制缓存在 ui_paint。
void ReleaseCommandResources()
{
	if (s_uiCursor) { DestroyCursor(s_uiCursor); s_uiCursor = nullptr; }
	s_uiCursorPath.clear();
}
