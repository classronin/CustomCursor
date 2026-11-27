// ui_layout.cpp - 纯几何：所有 RECT / 命中区 / 滑杆数学。只读 g，不写任何业务状态。
#include "core.h"
#include "ui_layout.h"
#include <cmath>
// 17 个类型要能全部落在面板里：空间不足时按可用高度压缩行高，最小 21px（再小就点不准了）
static int RoleRowHeight()
{
	RECT mp = MiddlePanelRect();
	// 顶上要让出「光标类型」这一行表头（S(8) 内边距 + S(24) 表头 + S(6) 间隙）
	int available = mp.bottom - mp.top - S(8) - S(24) - S(6);
	int wanted = available / kRoleCount;
	if (wanted < S(21)) wanted = S(21);
	if (wanted > S(30)) wanted = S(30);
	return wanted;
}

// ---------------------------------------------------------------- 几何

RECT ClientRect()
{
	RECT rc = {};
	if (g.hwnd) GetClientRect(g.hwnd, &rc);
	return rc;
}

RECT TitleRect()
{
	RECT rc = ClientRect();
	RECT out = { 0, 0, rc.right, TitleHeight() };
	return out;
}

RECT TitleButtonRect(int id)
{
	// 只有两个按钮：最小化(1)、关闭(3)。关闭钉最右，最小化在它左边。
	RECT tr = TitleRect();
	int w = S(44);
	int slot = (id == 3) ? 1 : 2;
	RECT out = { tr.right - w * slot, tr.top, tr.right - w * (slot - 1), tr.bottom };
	return out;
}

// 菜单项宽度 = 文字实际宽度 + 左右各 10px，不再用固定 76px：三个两字词并排却各占 76px，
// 「文件」右边会空出半个身位，看着像漏了一格。
const wchar_t* kMenuNames[3] = { L"文件", L"主题", L"作者" };

static int s_menuWidths[3] = { 0, 0, 0 };

static int s_menuScale = -1;

static void EnsureMenuMetrics()
{
	if (s_menuWidths[0] > 0 && s_menuScale == g.scale) return;
	HDC dc = GetDC(g.hwnd);
	if (!dc) return;
	for (int i = 0; i < 3; i++)
	{
		int w = TextWidth(dc, g_fontUI, kMenuNames[i]);
		w += S(20);                       // 左右各 10px 内边距
		if (w < S(44)) w = S(44);         // 再窄也不到 44：命中面积太小会点不着
		s_menuWidths[i] = w;
	}
	ReleaseDC(g.hwnd, dc);
	s_menuScale = g.scale;
}

void InvalidateMenuMetrics()
{
	s_menuScale = -1;
}

int MenuTopLeft(int index)
{
	EnsureMenuMetrics();
	int x = PadSize();
	for (int i = 0; i < index && i < 3; i++) x += s_menuWidths[i];
	return x;
}

RECT MenuTopRect(int index)
{
	EnsureMenuMetrics();
	RECT tr = TitleRect();
	int left = MenuTopLeft(index);
	int w = (index >= 0 && index < 3) ? s_menuWidths[index] : S(44);
	RECT out = { left, tr.bottom, left + w, tr.bottom + MenuHeight() };
	return out;
}

RECT MenuTopTextRect(int index)
{
	RECT rc = MenuTopRect(index);
	InflateRect(&rc, -S(10), 0);
	return rc;
}

// 每个菜单下面的下拉项数：文件 1 项（打开…）、主题 2 项（浅色/深色）、作者没有下拉（直接开面板）
int MenuDropItemCount(int menu)
{
	if (menu == 0) return 1;
	if (menu == 1) return 2;
	return 0;
}

RECT MenuDropRect()
{
	int menu = g.openMenu < 0 ? 0 : g.openMenu;
	RECT top = MenuTopRect(menu);
	int count = MenuDropItemCount(menu);
	if (count < 1) count = 1;
	// 主题只有两个词，不需要 212 宽的文件菜单那么宽
	int w = (menu == 1) ? S(150) : S(212);
	RECT out = { top.left, top.bottom, top.left + w, top.bottom + S(6) * 2 + S(28) * count };
	return out;
}

RECT MenuItemRect(int item)
{
	RECT drop = MenuDropRect();
	RECT out = { drop.left + S(4), drop.top + S(6) + S(28) * item, drop.right - S(4), drop.top + S(6) + S(28) * (item + 1) };
	return out;
}

RECT ContentRect()
{
	RECT rc = ClientRect();
	RECT out = { 0, TitleRect().bottom + MenuHeight(), rc.right, rc.bottom - BottomHeight() };
	return out;
}

void ColumnWidths(int& left, int& middle, int& right)
{
	int contentWidth = ClientRect().right;
	int inner = contentWidth - PadSize() * 2 - GapSize() * 2;
	if (inner < S(600)) inner = S(600);
	left = inner * 42 / 100;
	middle = inner * 26 / 100;
	right = inner - left - middle;
}

RECT LeftPanelRect()
{
	int l = 0, m = 0, r = 0;
	ColumnWidths(l, m, r);
	RECT c = ContentRect();
	RECT out = { PadSize(), c.top + PadSize(), PadSize() + l, c.bottom - PadSize() };
	return out;
}

RECT PreviewRect()
{
	RECT lp = LeftPanelRect();
	RECT out = { lp.left + PadSize(), lp.top + PadSize(), lp.right - PadSize(), lp.bottom - PadSize() - StatusHeight() };
	return out;
}

RECT StatusLineRect()
{
	RECT lp = LeftPanelRect();
	RECT out = { lp.left + PadSize(), lp.bottom - PadSize() - StatusHeight(), lp.right - PadSize(), lp.bottom - PadSize() };
	return out;
}

// 预览里素材框的四角命中：返回 0..3（左上/右上/左下/右下），-1 = 没命中。
// 取 12px 屏幕见方、居中压角点；框任一边 < 3×命中区（36px）时四角不接管，
// 否则四个命中区会互相重叠，抓角就成了抓整块（GIMP 用窄模式绕开这件事，这里直接退化）。
int AssetCornerAt(POINT pt)
{
	if (g_assetBoxW <= 0 || g_assetBoxH <= 0 || g_previewZoom <= 0.0) return -1;
	int hw = S(12);
	RECT ar = {
		g_previewX + (int)(g_assetBoxX * g_previewZoom),
		g_previewY + (int)(g_assetBoxY * g_previewZoom),
		g_previewX + (int)((g_assetBoxX + g_assetBoxW) * g_previewZoom),
		g_previewY + (int)((g_assetBoxY + g_assetBoxH) * g_previewZoom)
	};
	int arm = S(36);
	if (ar.right - ar.left < arm || ar.bottom - ar.top < arm) return -1;

	int xs[2] = { ar.left, ar.right };
	int ys[2] = { ar.top, ar.bottom };
	for (int i = 0; i < 4; i++)
	{
		int cx = xs[i % 2];
		int cy = ys[i / 2];
		if (pt.x >= cx - hw && pt.x <= cx + hw && pt.y >= cy - hw && pt.y <= cy + hw)
			return i;
	}
	return -1;
}

RECT MiddlePanelRect()
{
	int l = 0, m = 0, r = 0;
	ColumnWidths(l, m, r);
	RECT lp = LeftPanelRect();
	RECT c = ContentRect();
	RECT out = { lp.right + GapSize(), c.top + PadSize(), lp.right + GapSize() + m, c.bottom - PadSize() };
	return out;
}

RECT RoleRowRect(int index)
{
	RECT mp = MiddlePanelRect();
	int top = mp.top + S(8) + S(24);
	RECT out = { mp.left + S(6), top + RoleRowHeight() * index, mp.right - S(6), top + RoleRowHeight() * (index + 1) };
	return out;
}

RECT RightPanelRect()
{
	int l = 0, m = 0, r = 0;
	ColumnWidths(l, m, r);
	RECT mp = MiddlePanelRect();
	RECT c = ContentRect();
	RECT out = { mp.right + GapSize(), c.top + PadSize(), mp.right + GapSize() + r, c.bottom - PadSize() };
	return out;
}

// 15 档滑杆的坐标 ↔ 像素：1 档 = 32px，每档 +16px，15 档 = 256px（与系统「鼠标指针大小」同一套步长）
int SliderSizeForStep(int step)
{
	if (step < 0) step = 0;
	if (step >= SliderStepCount()) step = SliderStepCount() - 1;
	return 32 + step * 16;
}

int SliderStepForSize(int size)
{
	int step = (size - 32) / 16;
	if (step < 0) step = 0;
	if (step >= SliderStepCount()) step = SliderStepCount() - 1;
	return step;
}

int SliderKnobX(const RECT& track, int step)
{
	int span = track.right - track.left;
	if (span <= 0) return track.left;
	return track.left + span * step / (SliderStepCount() - 1);
}

int SliderStepAt(const RECT& track, int x)
{
	int span = track.right - track.left;
	if (span <= 0) return 0;
	int step = (int)(((double)(x - track.left) * (SliderStepCount() - 1) / span) + 0.5);
	return step;
}

// 尺寸组：数值框 + 15 档滑杆（1 档 = 32px，每档 +16px，15 档 = 256px）+ 系统设置入口
RECT SizeGroupRect()
{
	RECT rp = RightPanelRect();
	RECT out = { rp.left + PadSize(), rp.top + PadSize(), rp.right - PadSize(), rp.top + PadSize() + S(108) };
	return out;
}

// （旧的「锁定 1 档」勾选已删除：形态只由「形态」行的像素决定，动画恒按画布铺满）

// 15 档滑杆的轨道：1 档 = 32px、每档 +16px、15 档 = 256px（与系统「鼠标指针大小」同一套像素步长）
RECT SizeSliderRect()
{
	RECT sg = SizeGroupRect();
	RECT out = { sg.left + S(6), sg.top + S(58), sg.right - S(96), sg.top + S(58) + S(16) };
	return out;
}

RECT SizeSliderValueRect()
{
	RECT sg = SizeGroupRect();
	RECT out = { sg.right - S(88), sg.top + S(52), sg.right, sg.top + S(52) + S(24) };
	return out;
}

// 系统「鼠标指针大小」入口：调系统那一档比我们自己做缩放省得多（系统按 CursorBaseSize 重贴，效率最高）
RECT SystemSizeBtnRect()
{
	RECT sg = SizeGroupRect();
	RECT out = { sg.left, sg.top + S(86), sg.right, sg.top + S(86) + S(18) };
	return out;
}

RECT WidthEditRect()
{
	RECT sg = SizeGroupRect();
	// 右侧留出锁的位置：锁是灰的（长宽恒为正方形，没有第二种可能）
	RECT out = { sg.left, sg.top + S(24), sg.right - S(30), sg.top + S(24) + S(28) };
	return out;
}

// 系统光标恒为正方形：实测 LoadCursorFromFile 会把任意宽高一律拉伸到 32×32，
// 非方形输出在屏幕上必然变形。锁字形只做「已锁」的说明，不接受点击。
RECT SizeLockRect()
{
	RECT sg = SizeGroupRect();
	RECT out = { sg.right - S(26), sg.top + S(24), sg.right, sg.top + S(24) + S(28) };
	return out;
}

RECT UseGroupRect()
{
	RECT sg = SizeGroupRect();
	RECT out = { sg.left, sg.bottom + S(10), sg.right, sg.bottom + S(10) + S(78) };
	return out;
}

// 层序勾选：动画盖在箭头上（箭头在背后）
RECT LayerCheckRect()
{
	RECT ug = UseGroupRect();
	RECT out = { ug.left, ug.top + S(54), ug.right, ug.top + S(54) + S(20) };
	return out;
}

RECT UseBgRect()
{
	RECT ug = UseGroupRect();
	int w = ((ug.right - ug.left) - S(8)) / 2;
	RECT out = { ug.left, ug.top + S(22), ug.left + w, ug.top + S(22) + S(28) };
	return out;
}

RECT UseAnimRect()
{
	RECT b = UseBgRect();
	RECT out = { b.right + S(8), b.top, b.right + S(8) + (b.right - b.left), b.bottom };
	return out;
}

// 九宫格「素材相对箭头方位」已删除：素材位置直接在预览里按住拖就行（双击复位到默认落点）。
// 「距箭头」也已删除：位置既然能直接拖，间距就没有单独存在的意义（内部固定 8px 只做默认落点用）。
// 内部仍保留 role.anchor（默认 8 = 右下），只作为「没拖过时的默认落点」，界面上不再有入口。
RECT ScaleGroupRect()
{
	RECT ug = UseGroupRect();
	RECT out = { ug.left, ug.bottom + S(10), ug.right, ug.bottom + S(10) + S(50) };
	return out;
}

// 素材尺寸：数值框（不再是 −/＋ 按钮），单击进编辑、按住左右拖能选中多位数字、滚轮可加减
// 左侧留 S(64) 给行内标签
RECT ScaleEditRect()
{
	RECT sg = ScaleGroupRect();
	RECT out = { sg.left + S(64), sg.top + S(22), sg.right, sg.top + S(22) + S(26) };
	return out;
}

// 箭头来源（内置 / 素材）：形态行已删除，箭头几何恒为画布短边 0.375×0.625
RECT ArrowGroupRect()
{
	RECT sg = ScaleGroupRect();
	RECT out = { sg.left, sg.bottom + S(10), sg.right, sg.bottom + S(10) + S(58) };
	return out;
}

RECT ArrowBuiltinRect()
{
	RECT ag = ArrowGroupRect();
	int w = ((ag.right - ag.left) - S(8)) / 2;
	RECT out = { ag.left, ag.top + S(22), ag.left + w, ag.top + S(22) + S(28) };
	return out;
}

RECT ArrowAssetRect()
{
	RECT b = ArrowBuiltinRect();
	RECT out = { b.right + S(8), b.top, b.right + S(8) + (b.right - b.left), b.bottom };
	return out;
}

// 箭头占比：10–100% 相对箭头盒，大画布里要小箭头就往下调
RECT ArrowPctMinusRect()
{
	RECT ag = ArrowGroupRect();
	RECT out = { ag.left + S(58), ag.top + S(56), ag.left + S(58) + S(24), ag.top + S(56) + S(24) };
	return out;
}

RECT ArrowPctPlusRect()
{
	RECT ag = ArrowGroupRect();
	RECT out = { ag.right - S(24), ag.top + S(56), ag.right, ag.top + S(56) + S(24) };
	return out;
}

RECT ArrowPctValueRect()
{
	RECT m = ArrowPctMinusRect();
	RECT p = ArrowPctPlusRect();
	RECT out = { m.right + S(2), m.top, p.left - S(2), m.bottom };
	return out;
}

RECT ClearAssetRect()
{
	RECT rp = RightPanelRect();
	RECT out = { rp.left + PadSize(), rp.bottom - PadSize() - S(28), rp.right - PadSize(), rp.bottom - PadSize() };
	return out;
}

RECT BottomRect()
{
	RECT rc = ClientRect();
	RECT out = { 0, rc.bottom - BottomHeight(), rc.right, rc.bottom };
	return out;
}

// 按钮 id → 从右往左的位置。左边是批量/破坏性操作，右边是主操作和关闭，
// 「关闭」永远钉在最右（Windows 惯例），原来它夹在中间、恢复默认在最右，属于历史布局。
static int BottomButtonSlot(int id)
{
	switch (id)
	{
	case 3: return 1;   // 关闭
	case 2: return 2;   // 应用
	case 1: return 3;   // 恢复默认
	case 4: return 4;   // 整套应用
	case 5: return 5;   // 整套清除
	default: return id;
	}
}

RECT BottomButtonRect(int id)
{
	RECT br = BottomRect();
	int w = S(88);
	int h = S(32);
	int gap = S(8);
	int slot = BottomButtonSlot(id);
	int right = br.right - PadSize() - (w + gap) * (slot - 1);
	RECT out = { right - w, br.top + (br.bottom - br.top - h) / 2, right, br.top + (br.bottom - br.top - h) / 2 + h };
	return out;
}

// ---------------------------------------------------------------- 命中

int TitleButtonAt(POINT pt)
{
	const int ids[2] = { 1, 3 };   // 最小化、关闭（最大化已移除）
	for (int id : ids)
	{
		RECT rc = TitleButtonRect(id);
		if (HitRect(rc, pt)) return id;
	}
	return 0;
}

int MenuTopAt(POINT pt)
{
	for (int i = 0; i < 3; i++)   // 文件 / 设置 / 作者
	{
		RECT rc = MenuTopRect(i);
		if (HitRect(rc, pt)) return i;
	}
	return -1;
}

int MenuItemAt(POINT pt)
{
	if (g.openMenu < 0) return -1;
	int count = MenuDropItemCount(g.openMenu);
	RECT drop = MenuDropRect();
	if (!HitRect(drop, pt)) return -1;
	for (int i = 0; i < count; i++)
	{
		RECT item = MenuItemRect(i);
		if (HitRect(item, pt)) return i;
	}
	return -1;
}

int BottomButtonAt(POINT pt)
{
	for (int id = 1; id <= 5; id++)
	{
		RECT rc = BottomButtonRect(id);
		if (HitRect(rc, pt)) return id;
	}
	return 0;
}

int RoleRowAt(POINT pt)
{
	for (int i = 0; i < kRoleCount; i++)
	{
		RECT rc = RoleRowRect(i);
		if (HitRect(rc, pt)) return i;
	}
	return -1;
}

int EditAt(POINT pt)
{
	if (HitRect(WidthEditRect(), pt)) return 1;   // 画布
	if (HitRect(ScaleEditRect(), pt)) return 3;   // 素材尺寸
	return 0;
}

// 编辑框 -> 矩形：拖选、插入符定位都靠它，避免到处写三元表达式写错框
RECT EditRectForField(int field)
{
	if (field == 3) return ScaleEditRect();
	return WidthEditRect();
}

int UseBtnAt(POINT pt)
{
	if (HitRect(UseBgRect(), pt)) return 1;
	if (HitRect(UseAnimRect(), pt)) return 2;
	return 0;
}

int ArrowBtnAt(POINT pt)
{
	if (HitRect(ArrowBuiltinRect(), pt)) return 1;
	if (HitRect(ArrowAssetRect(), pt)) return 2;
	return 0;
}

bool ClearBtnAt(POINT pt)
{
	RECT rc = ClearAssetRect();
	return HitRect(rc, pt);
}

// 「指针 1–15 档」与「形态1档」两行已删除，这里不再有对应命中区

// ---------------------------------------------------------------- 绘制工具

// 布局照 ImageEditor 的 About：两行字（22px 行距）+ 200×200 二维码，整块 200 宽、水平居中。
// 面板底色固定深色：二维码是白底，「请我喝杯咖啡」是白字，白底面板上根本看不见。
RECT AboutPanelRect()
{
	int content = S(200);
	int pad = S(16);
	int w = content + pad * 2;
	int h = pad + AboutLineHeight(0) + AboutLineHeight(1) + S(10) + content + pad;
	RECT c = ClientRect();
	int x = c.left + (c.right - c.left - w) / 2;
	int y = c.top + (c.bottom - c.top - h) / 2;
	RECT out = { x, y, x + w, y + h };
	return out;
}

// 第 line 行标题的格子：左 = 面板左 + 16，宽 = 200，高 = AboutLineHeight(line)，两行紧挨着
RECT AboutLineRect(int line)
{
	RECT p = AboutPanelRect();
	int left = p.left + S(16);
	int top = p.top + S(16) + (line == 0 ? 0 : AboutLineHeight(0));
	RECT out = { left, top, left + AboutContentWidth(), top + AboutLineHeight(line) };
	return out;
}


// 预览放大倍数必须和 DrawCanvasPreview 用的是同一个公式，否则拖动会跑偏
double PreviewZoom(const RECT& rc)
{
	if (!g_canvas.valid()) return 1.0;
	int boxW = rc.right - rc.left;
	int boxH = rc.bottom - rc.top;
	if (boxW <= 0 || boxH <= 0) return 1.0;
	double fit = (double)boxW / g_canvas.width;
	double fitH = (double)boxH / g_canvas.height;
	if (fitH < fit) fit = fitH;
	double zoom = fit >= 1.0 ? std::floor(fit) : fit;
	if (zoom < 0.25) zoom = 0.25;
	if (zoom > 16.0) zoom = 16.0;
	return zoom;
}

// 点击/拖选的落点：离哪个字符边界最近就是哪个下标（0..len）
int EditIndexAtX(const RECT& rc, const std::wstring& text, int x)
{
	int count = (int)text.size();
	int rel = x - (rc.left + S(8));
	if (rel <= 0) return 0;
	int best = count;
	int bestDist = 0x7fffffff;
	HDC dc = GetDC(g.hwnd);
	for (int i = 0; i <= count; i++)
	{
		int w = i == 0 ? 0 : TextWidth(dc, g_fontUI, text.substr(0, (size_t)i));
		int dist = rel > w ? rel - w : w - rel;
		if (dist < bestDist) { bestDist = dist; best = i; }
	}
	if (g.hwnd) ReleaseDC(g.hwnd, dc);
	return best;
}
