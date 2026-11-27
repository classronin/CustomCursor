// ui_input.cpp - 事件：鼠标/键盘/滚轮/DPI，插入符、拖拽状态机。只做事件到命令的翻译。
#include "core.h"
#include "ui_layout.h"
#include "ui_commands.h"
#include "ui_paint.h"
#include "ui_input.h"

// 插入符闪烁：500ms 一相。看不清自己在哪个框里打字，就是没闪。
static void StartCaretBlink()
{
	g.caretOn = true;
	if (g.hwnd) SetTimer(g.hwnd, kTimerCaret, 500, nullptr);
}

void StopCaretBlink()
{
	g.caretOn = true;
	if (g.hwnd) KillTimer(g.hwnd, kTimerCaret);
}

void CommitEdit()
{
	if (g.editField == 0) return;
	int field = g.editField;
	int value = 0;
	bool any = false;
	for (wchar_t ch : g.editBuffer)
	{
		if (ch >= L'0' && ch <= L'9') { value = value * 10 + (ch - L'0'); any = true; }
	}
	g.editField = 0;
	g.editBuffer.clear();
	g.editSelAnchor = g.editSelCaret = 0;
	g.editDragging = false;
	StopCaretBlink();

	// 素材尺寸：清空 = 回到「自动」（assetPx = 0 = 半画布）
	if (field == 3)
	{
		SetAssetPx(any ? value : 0, any ? L"编辑框" : L"自动 = 半画布");
		return;
	}
	// 画布：清空 = 不动
	if (!any)
	{
		Invalid(ClientRect());
		return;
	}
	SetCanvasSizePx(value);
}

void OnChar(wchar_t ch)
{
	if (g.editField == 0) return;
	g.caretOn = true;   // 一按键插入符立刻回到「亮」，不用等下一相
	if (ch == L'\r' || ch == L'\n') { CommitEdit(); return; }
	// 有选区就先删掉选区（拖选之后直接打字覆盖）
	int a = g.editSelAnchor, b = g.editSelCaret;
	int len = (int)g.editBuffer.size();
	if (a > len) a = len;
	if (b > len) b = len;
	if (a > b) { int t = a; a = b; b = t; }
	if (ch == 8)
	{
		if (a != b)
		{
			g.editBuffer.erase((size_t)a, (size_t)(b - a));
			g.editSelAnchor = g.editSelCaret = a;
		}
		else if (a > 0)
		{
			g.editBuffer.erase((size_t)(a - 1), 1);
			g.editSelAnchor = g.editSelCaret = a - 1;
		}
		Invalid(ClientRect());
		return;
	}
	if (ch < L'0' || ch > L'9') return;
	if (a != b)
	{
		g.editBuffer.erase((size_t)a, (size_t)(b - a));
		g.editSelAnchor = g.editSelCaret = a;
	}
	if (g.editBuffer.size() >= 3) return;
	g.editBuffer.insert((size_t)g.editSelCaret, 1, ch);
	g.editSelAnchor = g.editSelCaret = g.editSelCaret + 1;
	Invalid(ClientRect());
}

// ---------------------------------------------------------------- 交互

void BeginTitleDrag()
{
	if (IsZoomed(g.hwnd))
	{
		RECT wr = {};
		GetWindowRect(g.hwnd, &wr);
		ShowWindow(g.hwnd, SW_RESTORE);
		GetWindowRect(g.hwnd, &wr);
		POINT cursor = {};
		GetCursorPos(&cursor);
		int newLeft = cursor.x - (wr.right - wr.left) / 2;
		int newTop = cursor.y - S(18);
		SetWindowPos(g.hwnd, nullptr, newLeft, newTop, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
	}
	g.dragTitle = true;
	GetCursorPos(&g.dragCursorPos);
	GetWindowRect(g.hwnd, &g.dragStartRect);
	SetCapture(g.hwnd);
}

void EndTitleDrag()
{
	if (!g.dragTitle) return;
	g.dragTitle = false;
	if (GetCapture() == g.hwnd) ReleaseCapture();
	SaveConfig();
}

// hover 命中：算出新命中块，与 g.hover* 比对，把「画过 hover 底色的矩形」逐块写进 dirty
// （旧命中块 + 新命中块各一次），然后更新 g.hover*。返回块数，0 = 没有任何变化。
// 单独成函数是为了 uicheck --hoverdirty 能直接拿到失效表，和整帧重画逐像素比。
int UpdateHover(POINT pt, RECT* dirty, int maxCount)
{
	int titleBtn = TitleButtonAt(pt);
	int menuTop = MenuTopAt(pt);
	int menuItem = MenuItemAt(pt);
	// 作者面板是浮层：面板底下的一切都不参与命中，否则底下按钮会亮、状态栏乱提示
	bool blocked = g.openMenu >= 0 || g.showAbout;
	int bottomBtn = blocked ? 0 : BottomButtonAt(pt);
	int roleRow = blocked ? -1 : RoleRowAt(pt);
	int edit = blocked ? 0 : EditAt(pt);
	int useBtn = blocked ? 0 : UseBtnAt(pt);
	int arrowBtn = blocked ? 0 : ArrowBtnAt(pt);
	int clearBtn = (!blocked && ClearBtnAt(pt)) ? 1 : 0;
	int layerBtn = (!blocked && HitRect(LayerCheckRect(), pt)) ? 1 : 0;
	int sysSize = (!blocked && HitRect(SystemSizeBtnRect(), pt)) ? 1 : 0;
	int slider = 0;
	if (!blocked)
	{
		RECT track = SizeSliderRect();
		RECT hit = { track.left - S(6), track.top - S(8), track.right + S(6), track.bottom + S(8) };
		if (HitRect(hit, pt)) slider = 1;
	}

	// 绘制层按 g.hover* 画的底色全部落在本表列出的矩形内，表外没有 hover 痕迹
	int n = 0;
	auto add = [&](const RECT& r) { if (n < maxCount) dirty[n++] = r; };
	if (titleBtn != g.hoverTitleBtn) add(TitleRect());
	if (menuTop != g.hoverMenuTop)
	{
		RECT bar = ClientRect();
		bar.top = TitleHeight();
		bar.bottom = bar.top + MenuHeight();
		add(bar);
	}
	if (menuItem != g.hoverMenuItem) add(MenuDropRect());
	if (bottomBtn != g.hoverBottomBtn) add(BottomRect());
	if (roleRow != g.hoverRoleRow)
	{
		if (g.hoverRoleRow >= 0) add(RoleRowRect(g.hoverRoleRow));
		if (roleRow >= 0) add(RoleRowRect(roleRow));
	}
	if (edit != g.hoverEdit)
	{
		if (g.hoverEdit) add(EditRectForField(g.hoverEdit));
		if (edit) add(EditRectForField(edit));
	}
	if (useBtn != g.hoverUse) add(UseGroupRect());
	if (arrowBtn != g.hoverArrowBtn) add(ArrowGroupRect());
	if (layerBtn != g.hoverLayer) add(LayerCheckRect());
	if (clearBtn != g.hoverClear) add(ClearAssetRect());
	if (sysSize != g.hoverSysSize) add(SystemSizeBtnRect());

	g.hoverTitleBtn = titleBtn;
	g.hoverMenuTop = menuTop;
	g.hoverMenuItem = menuItem;
	g.hoverBottomBtn = bottomBtn;
	g.hoverRoleRow = roleRow;
	g.hoverEdit = edit;
	g.hoverUse = useBtn;
	g.hoverArrowBtn = arrowBtn;
	g.hoverClear = clearBtn;
	g.hoverLayer = layerBtn;
	g.hoverSysSize = sysSize;
	g.hoverSlider = slider;
	return n;
}

void OnMouseMove(POINT pt)
{
	if (g.dragTitle)
	{
		POINT cursor = {};
		GetCursorPos(&cursor);
		int dx = cursor.x - g.dragCursorPos.x;
		int dy = cursor.y - g.dragCursorPos.y;
		SetWindowPos(g.hwnd, nullptr, g.dragStartRect.left + dx, g.dragStartRect.top + dy, 0, 0,
			SWP_NOSIZE | SWP_NOZORDER);
		return;
	}

	// 拖选：编辑框里按住左右拖 = 选中若干位数字（就是输入框的标准行为）
	if (g.editField && g.editDragging)
	{
		if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0)
		{
			g.editDragging = false;
		}
		else
		{
			int field = g.editField;
			RECT rc = EditRectForField(field);
			g.editSelCaret = EditIndexAtX(rc, g.editBuffer, pt.x);
			g.caretOn = true;
			Invalid(ClientRect());
			return;
		}
	}

	// 预览四角：等比缩放（对角顶角固定，只改长边像素）
	if (g.dragResize)
	{
		if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0)
		{
			g.dragResize = 0;
		}
		else if (ResizeAssetTo(pt))
		{
			return;
		}
	}

	// 预览里按住拖：整体移动素材/动画（改的是该类型的 offset）
	if (g.dragAsset)
	{
		if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0)
		{
			g.dragAsset = false;
		}
		else
		{
			// 屏幕位移 ÷ 放大倍数 = 画布位移（四舍五入，不累计小数）
			double zoom = PreviewZoom(PreviewRect());
			if (zoom <= 0.0) zoom = 1.0;
			int dx = (int)(((double)pt.x - (double)g.dragAssetX) / zoom + (((double)pt.x >= (double)g.dragAssetX) ? 0.5 : -0.5));
			int dy = (int)(((double)pt.y - (double)g.dragAssetY) / zoom + (((double)pt.y >= (double)g.dragAssetY) ? 0.5 : -0.5));
			SetAssetOffset(g.dragOffsetX + dx, g.dragOffsetY + dy);
			SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
			return;
		}
	}

	if (g.dragSlider)
	{
		if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0)
		{
			g.dragSlider = false;
			if (GetCapture() == g.hwnd) ReleaseCapture();
		}
		else
		{
			SetSliderStep(SliderStepAt(SizeSliderRect(), (int)pt.x));
			return;
		}
	}

	RECT dirty[16];
	int n = UpdateHover(pt, dirty, 16);
	bool changed = n > 0;
	int edit = g.hoverEdit, sysSize = g.hoverSysSize, slider = g.hoverSlider, bottomBtn = g.hoverBottomBtn;
	int titleBtn = g.hoverTitleBtn;
	if (changed && g.hwnd)
		for (int i = 0; i < n; i++) InvalidateRect(g.hwnd, &dirty[i], FALSE);
	// 尺寸框的用法：输入数字，或按住拖选（只选不取值）
	if (changed && edit && g.hoverEdit == edit && g.editField == 0)
	{
		if (edit == 1)
			SetStatus(L"尺寸：单击进编辑；按住左右拖可选中多位数字");
		else
			SetStatus(L"素材尺寸：单击进编辑（8–512px），滚轮每格 8px，Shift 2px");
	}
	if (changed && sysSize && !g.editField)
		SetStatus(L"系统「鼠标指针大小」：调系统档位后回来按「应用」，系统按那一档重贴，比程序内缩放省");
	if (changed && slider && !g.editField)
		SetStatus(L"尺寸滑杆：1 档 32px → 15 档 256px，每档 +16px；拖动即时改画布，再按「应用」贴到桌面");

	// 光标形状
	LPCWSTR shape = IDC_ARROW;
	if (g.dragTitle) shape = IDC_ARROW;
	else if (titleBtn) shape = IDC_ARROW;
	else if (g.hoverEdit || bottomBtn) shape = IDC_HAND;
	else if (g.hoverUse || g.hoverArrowBtn || g.hoverClear || g.hoverLayer || g.hoverSysSize || g.hoverSlider) shape = IDC_HAND;
	else if (g.hoverRoleRow >= 0 || g.hoverMenuTop >= 0 || g.hoverMenuItem >= 0) shape = IDC_HAND;
	// 平常区域不要拿系统箭头去覆盖自己的光标：应用过之后窗口里就该一直是新光标
	SetCursor(shape == IDC_ARROW ? CurrentUiCursor() : LoadCursorW(nullptr, shape));
}

void OnLButtonDown(POINT pt)
{
	// 作者面板：面板内点哪儿都吞掉（没有按钮），点面板外收起
	if (g.showAbout)
	{
		if (!HitRect(AboutPanelRect(), pt)) { CloseAbout(); return; }
		return;
	}

	if (g.openMenu >= 0)
	{
		int item = MenuItemAt(pt);
		if (item >= 0)
		{
			int menu = g.openMenu;
			g.openMenu = -1;
			Invalid(ClientRect());
			if (menu == 0 && item == 0) OpenAssetDialog();
			else if (menu == 1) SetUiTheme(item == 1);
			return;
		}
		if (MenuTopAt(pt) < 0)
		{
			// 点下拉外面（或下拉的边距）：只关菜单，这一次点击不往下传
			// 否则「文件 → 打开」之后顺手点右下角的「应用」，会在你只想关菜单的时候把光标真改掉
			g.openMenu = -1;
			Invalid(ClientRect());
			return;
		}
	}

	int titleBtn = TitleButtonAt(pt);
	if (titleBtn == 1) { ShowWindow(g.hwnd, SW_MINIMIZE); return; }
	if (titleBtn == 3) { PostMessageW(g.hwnd, WM_CLOSE, 0, 0); return; }

	RECT title = TitleRect();
	if (HitRect(title, pt)) { BeginTitleDrag(); return; }

	int menuTop = MenuTopAt(pt);
	if (menuTop == 2) { OpenAbout(); return; }
	if (menuTop == 0 || menuTop == 1)
	{
		// 主题不再是弹面板，而是和文件一样拉一个下拉，点了就换
		g.openMenu = (g.openMenu == menuTop) ? -1 : menuTop;
		Invalid(ClientRect());
		return;
	}

	// 底栏：id 1 恢复默认 2 应用 3 关闭 4 整套应用 5 整套清除（关闭钉最右，见 BottomButtonSlot）
	int bottomBtn = BottomButtonAt(pt);
	switch (bottomBtn)
	{
	case 1: CommandRestoreDefault(); return;
	case 2: CommandApplyAll(); return;
	case 3: CommitEdit(); PostMessageW(g.hwnd, WM_CLOSE, 0, 0); return;
	case 4: CommandApplyWhole(); return;
	case 5: CommandClearAll(); return;
	}

	// 「指针 1–15 档」整行已删除：不再调 SetPointerBaseSize、不再联动系统基准

	// 15 档滑杆：按下即套用，按住左右拖连续换档（步长 16px，和系统「鼠标指针大小」一致）
	{
		RECT track = SizeSliderRect();
		RECT hit = { track.left - S(6), track.top - S(8), track.right + S(6), track.bottom + S(8) };
		if (HitRect(hit, pt))
		{
			CommitEdit();
			g.dragSlider = true;
			SetCapture(g.hwnd);
			SetSliderStep(SliderStepAt(track, (int)pt.x));
			return;
		}
	}

	// 系统「鼠标指针大小」：直接跳系统设置那一页（调档由系统负责，效率最高）
	if (HitRect(SystemSizeBtnRect(), pt))
	{
		CommitEdit();
		if (OpenSystemCursorSizeSettings())
			SetStatus(L"已打开系统设置 →「鼠标指针大小」；调完档位回来按「应用」即可");
		else
			SetStatus(L"打不开系统设置：请在 设置 → 辅助功能 → 鼠标指针 里手动调", true);
		return;
	}

	int useBtn = UseBtnAt(pt);
	if (useBtn) { SetAssetUse(useBtn == 1 ? 0 : 1); return; }

	// 层序勾选：动画盖在箭头上（默认开）
	if (HitRect(LayerCheckRect(), pt)) { ToggleAnimInFront(); return; }

	int arrowBtn = ArrowBtnAt(pt);
	if (arrowBtn) { SetArrowSource(arrowBtn == 2); return; }

	if (ClearBtnAt(pt)) { ClearRoleAsset(); return; }

	int row = RoleRowAt(pt);
	if (row >= 0)
	{
		CommitEdit();
		SelectRole(row);
		return;
	}

	int edit = EditAt(pt);
	if (edit)
	{
		CommitEdit();
		// 按下即进编辑：插入符落在点到的字符边界，按住左右拖就选一段数字（标准输入框行为）
		g.editField = edit;
		g.editBuffer = EditFieldText(edit);
		g.editSelAnchor = EditIndexAtX(EditRectForField(edit), g.editBuffer, (int)pt.x);
		g.editSelCaret = g.editSelAnchor;
		g.editDragging = true;
		StartCaretBlink();
		SetCapture(g.hwnd);
		Invalid(ClientRect());
		return;
	}

	// 预览区：按住拖 = 整体移动素材/动画（可拖到画布内任何位置）
	if (HitRect(PreviewRect(), pt) && g_canvas.valid())
	{
		RoleState& role = CurRole();
		int corner = AssetCornerAt(pt);
		if (corner >= 0)
		{
			// 四角 = 等比缩放：对角顶角固定，松手才落盘（assetPx + 修正后的 offset）
			g.dragResize = corner + 1;
			g.dragResizeStartPx = EffectiveAssetPx();
			g.dragResizeAnchorX = (corner % 2 == 0) ? g_assetBoxX + g_assetBoxW : g_assetBoxX;
			g.dragResizeAnchorY = (corner / 2 == 0) ? g_assetBoxY + g_assetBoxH : g_assetBoxY;
			SetCapture(g.hwnd);
			SetStatus(L"缩放素材：对角顶角固定，只改长边像素（等比、正方形）；松手保存，双击复位");
			Invalid(ClientRect());
			return;
		}
		g.dragAsset = true;
		g.dragAssetX = (int)pt.x;
		g.dragAssetY = (int)pt.y;
		g.dragOffsetX = role.offsetX;
		g.dragOffsetY = role.offsetY;
		SetCapture(g.hwnd);
		SetStatus(L"拖动素材：松手保存位置；滚轮等比缩放（上限 = 画布）；四角按住拖可等比缩放");
		Invalid(ClientRect());
		return;
	}

	if (g.editField) CommitEdit();
}

void OnLButtonUp(POINT pt)
{
	EndTitleDrag();
	if (g.dragSlider)
	{
		g.dragSlider = false;
		if (GetCapture() == g.hwnd) ReleaseCapture();
		EndSliderDrag();
		return;
	}
	if (g.editDragging)
	{
		g.editDragging = false;
		if (GetCapture() == g.hwnd) ReleaseCapture();
		Invalid(ClientRect());
		return;
	}
	if (g.dragResize)
	{
		g.dragResize = 0;
		if (GetCapture() == g.hwnd) ReleaseCapture();
		EndAssetResize();
		return;
	}
	if (g.dragAsset)
	{
		g.dragAsset = false;
		if (GetCapture() == g.hwnd) ReleaseCapture();
		EndAssetDrag();
		return;
	}
}

void OnLButtonDblClk(POINT pt)
{
	if (g.showAbout) { if (!HitRect(AboutPanelRect(), pt)) CloseAbout(); return; }
	if (TitleButtonAt(pt)) return;
	RECT title = TitleRect();
	if (HitRect(title, pt)) return;   // 双击标题不再最大化：窗口尺寸固定，不做这一手
	// 双击预览 = 一键回「自动」：位置归零 + 尺寸回半画布（拖飞了 / 四角误拖成个小方块，都能一步回来）
	if (g.openMenu < 0 && HitRect(PreviewRect(), pt) && g_canvas.valid())
	{
		ResetAssetPlacement();
		return;
	}
	// 双击数值框 = 全选数字（接着直接打字就覆盖，不用先按退格）
	int edit = EditAt(pt);
	if (edit)
	{
		CommitEdit();
		g.editField = edit;
		g.editBuffer = EditFieldText(edit);
		g.editSelAnchor = 0;
		g.editSelCaret = (int)g.editBuffer.size();
		g.editDragging = false;
		StartCaretBlink();
		Invalid(ClientRect());
	}
}

bool OnKeyDown(WPARAM key, LPARAM)
{
	bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
	bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;

	if (key == VK_ESCAPE)
	{
		if (g.showAbout) { CloseAbout(); return true; }
		if (g.openMenu >= 0) { g.openMenu = -1; Invalid(ClientRect()); return true; }
		if (g.editField) { CommitEdit(); return true; }
		return false;
	}
	if (key == VK_RETURN)
	{
		if (g.editField) { CommitEdit(); return true; }
		return false;
	}
	if (alt && (key == 'F' || key == 'f'))
	{
		g.openMenu = 0;
		Invalid(ClientRect());
		return true;
	}
	if (alt && (key == 'S' || key == 's'))
	{
		// 老快捷键保留：直接拉开「主题」下拉（设置面板已经不弹了）
		g.openMenu = 1;
		Invalid(ClientRect());
		return true;
	}
	if (ctrl && (key == 'O' || key == 'o'))
	{
		g.openMenu = -1;
		Invalid(ClientRect());
		OpenAssetDialog();
		return true;
	}
	if (key == VK_TAB && g.editField)
	{
		// 三个数值框按 Tab 顺次跳：画布 → 素材尺寸 → 距箭头 → 画布
		int field = g.editField == 1 ? 3 : 1;
		CommitEdit();
		g.editField = field;
		g.editBuffer = EditFieldText(field);
		g.editSelAnchor = 0;
		g.editSelCaret = (int)g.editBuffer.size();
		StartCaretBlink();
		Invalid(ClientRect());
		return true;
	}
	return false;
}

void OnDpiChanged(HWND hwnd, int dpi)
{
	g.dpi = dpi;
	g.scale = MulDiv(dpi, 100, 96);
	ApplyFonts();
	InvalidateRect(hwnd, nullptr, FALSE);
}

// 滚轮：数值框上直接改数值（−/＋ 按钮删了，滚轮是它们的替代品）；预览里 = 等比缩放素材
void OnMouseWheel(POINT pt, int delta)
{
	if (g.showAbout || g.openMenu >= 0) return;
	// 滚轮按绝对像素走：每格 8px，Shift 精调 2px
	int stepPx = (GetKeyState(VK_SHIFT) & 0x8000) ? 2 : 8;

	// 滑杆上滚轮 = 换档（每格一档 16px）
	{
		RECT track = SizeSliderRect();
		RECT hit = { track.left - S(6), track.top - S(8), track.right + S(6), track.bottom + S(8) };
		if (HitRect(hit, pt))
		{
			CommitEdit();
			SetSliderStep(SliderStepForSize(g.outW) + (delta > 0 ? 1 : -1));
			return;
		}
	}

	if (HitRect(ScaleEditRect(), pt))
	{
		CommitEdit();
		SetAssetPx(EffectiveAssetPx() + (delta > 0 ? stepPx : -stepPx), L"滚轮");
		return;
	}

	if (!g_canvas.valid() || !HitRect(PreviewRect(), pt)) return;
	CommitEdit();
	SetAssetPx(EffectiveAssetPx() + (delta > 0 ? stepPx : -stepPx), L"滚轮");
}
