// ui_paint.cpp - 整帧自绘：标题栏/菜单/三栏/底栏/作者面板/预览，以及它们自有的 GDI 资源。
#include "core.h"
#include "resource.h"
#include "ClassRonin_QRData.h"
#include "ui_layout.h"
#include "ui_commands.h"
#include "ui_paint.h"

// ---------------------------------------------------------------- 界面自有的 GDI 资源
// 规则：谁 Create 谁 Delete，全部集中在 ReleasePaintResources()，由 p7 在 WM_DESTROY 调。
static HBITMAP s_qrBitmap = nullptr;        // 作者面板二维码 200×200（顶向下 DIB）
static void*    s_qrBits = nullptr;
static PaintSurface s_surface;              // WM_PAINT 的双缓冲表面
static HICON    s_titleIcon = nullptr;      // 标题栏左上角的应用图标（IDI_APP 按当前 DPI 取一份）
static int      s_titleIconPx = 0;

static void DrawButtons(HDC dc, const RECT& rc, const std::wstring& label, bool primary, bool hovered, bool active)
{
	COLORREF bg = primary ? (hovered ? g_theme.accentHover : g_theme.accent) : (hovered ? g_theme.hover : g_theme.panelAlt);
	if (active) bg = primary ? g_theme.accent : g_theme.pressed;
	Fill(dc, rc, bg);
	Frame(dc, rc, primary ? (hovered ? g_theme.accentHover : g_theme.accent) : g_theme.border);
	TextAt(dc, label, rc, primary ? g_theme.onAccent : g_theme.text, g_fontUI,
		DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
}

static void DrawTitleGlyphs(HDC dc)
{
	RECT tr = TitleRect();
	const int ids[2] = { 1, 3 };   // 最小化、关闭
	for (int id : ids)
	{
		RECT rc = TitleButtonRect(id);
		bool hovered = g.hoverTitleBtn == id;
		COLORREF bg = hovered ? g_theme.hover : g_theme.panel;
		Fill(dc, rc, bg);

		COLORREF ink = g_theme.text;
		int cx = (rc.left + rc.right) / 2;
		int cy = (rc.top + rc.bottom) / 2;
		int half = S(5);
		if (id == 1)
		{
			Line(dc, cx - half, cy + S(4), cx + half, cy + S(4), ink);
		}
		else
		{
			Line(dc, cx - half, cy - half, cx + half, cy + half, ink);
			Line(dc, cx - half, cy + half, cx + half, cy - half, ink);
		}
		Line(dc, rc.left, rc.bottom - 1, rc.left, rc.bottom - 1, g_theme.borderSoft);
	}
}

// 标题栏图标：和 exe 里是同一份 IDI_APP（app.ico），按当前 DPI 的边长取一次就留着，
// 免得每帧 LoadImage；DPI 变了（size 变了）重建。资源取不到时退回自绘箭头，不至于开天窗。
static HICON TitleIcon(int px)
{
	if (s_titleIcon && s_titleIconPx == px) return s_titleIcon;
	if (s_titleIcon) { DestroyIcon(s_titleIcon); s_titleIcon = nullptr; }
	s_titleIcon = (HICON)LoadImageW(g.instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, px, px, LR_DEFAULTCOLOR);
	s_titleIconPx = px;
	return s_titleIcon;
}

static void DrawTitleBar(HDC dc)
{
	RECT tr = TitleRect();
	Fill(dc, tr, g_theme.panel);
	Line(dc, tr.left, tr.bottom - 1, tr.right, tr.bottom - 1, g_theme.border);

	// 20px = app.ico 里的原生一格：按原生尺寸画，Windows 不用缩放，白边和箭头才是硬的
	int icon = S(20);
	RECT glyph = { tr.left + PadSize(), (tr.top + tr.bottom - icon) / 2, tr.left + PadSize() + icon, (tr.top + tr.bottom - icon) / 2 + icon };
	HICON appIcon = TitleIcon(icon);
	if (appIcon) DrawIconEx(dc, glyph.left, glyph.top, appIcon, icon, icon, 0, nullptr, DI_NORMAL);
	else DrawArrowGlyph(dc, glyph, g_theme.text, g_theme.text);

	RECT text = { glyph.right + S(10), tr.top, tr.right - S(140), tr.bottom };
	TextAt(dc, L"Custom Cursor", text, g_theme.text, g_fontTitle, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	DrawTitleGlyphs(dc);
}

static void DrawMenuBar(HDC dc)
{
	RECT tr = TitleRect();
	RECT bar = { 0, tr.bottom, tr.right, tr.bottom + MenuHeight() };
	Fill(dc, bar, g_theme.bg);
	Line(dc, bar.left, bar.bottom - 1, bar.right, bar.bottom - 1, g_theme.borderSoft);

	const wchar_t* names[3] = { kMenuNames[0], kMenuNames[1], kMenuNames[2] };
	for (int i = 0; i < 3; i++)
	{
		RECT rc = MenuTopRect(i);
		bool active = g.openMenu == i || g.hoverMenuTop == i || (i == 2 && g.showAbout);
		if (active) Fill(dc, rc, g_theme.hover);
		TextAt(dc, names[i], MenuTopTextRect(i), active ? g_theme.text : g_theme.text,
			g_fontUI, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	}
}

// ---------------------------------------------------------------- 作者面板

static void EnsureQrBitmap(HDC dc)
{
	if (s_qrBitmap || s_qrBits) return;
	std::vector<uint8_t> px;
	if (!ClassRonin::QRCode::Decode(px, ClassRonin::QRCode::PixelFormat::Bgra32) ||
		px.size() < (size_t)ClassRonin::QRCode::Width * ClassRonin::QRCode::Height * 4) return;
	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth = ClassRonin::QRCode::Width;
	bi.bmiHeader.biHeight = -ClassRonin::QRCode::Height;   // 顶向下：Decode 出来的就是这个顺序
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;
	s_qrBitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &s_qrBits, nullptr, 0);
	if (!s_qrBitmap || !s_qrBits)
	{
		if (s_qrBitmap) DeleteObject(s_qrBitmap);
		s_qrBitmap = nullptr;
		s_qrBits = nullptr;
		return;
	}
	memcpy(s_qrBits, px.data(), px.size());
}

// ---------------------------------------------------------------- 作者面板标题字

static HFONT s_fontAbout[2] = {};     // 两行标题各自的字号，按 AboutFontPx 建，DPI 变了重建
static int   s_fontAboutPx[2] = {};

static HFONT MakePxFont(int px)
{
	return CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS,
		L"Microsoft YaHei UI");
}

HFONT AboutFont(HDC, int line)
{
	if (line < 0 || line > 1) return nullptr;
	int px = AboutFontPx(line);
	if (!s_fontAbout[line] || s_fontAboutPx[line] != px)
	{
		if (s_fontAbout[line]) DeleteObject(s_fontAbout[line]);
		s_fontAbout[line] = MakePxFont(px);
		s_fontAboutPx[line] = px;
	}
	return s_fontAbout[line];
}

int AboutTextNaturalWidth(HDC dc, int line)
{
	static const wchar_t* kText[2] = { L"ClassRonin", L"请我喝杯咖啡" };
	return TextWidth(dc, AboutFont(dc, line), kText[line]);
}

// 一行文字从格子左边起正好铺满格宽：字距 = 原字距 + 均分余量（余数给前几个间隙），竖直在格子内居中。
// 不拉伸字形（横拉会把笔画压扁），也不靠稀疏字距硬撑（字号已经放大到自然宽度贴着 200，余量只有几像素）。
static void TextFillWidth(HDC dc, const wchar_t* text, const RECT& cell, COLORREF color, HFONT font)
{
	int n = (int)wcslen(text);
	int width = cell.right - cell.left;
	HGDIOBJ old = SelectObject(dc, font);
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, color);
	SIZE ext = {};
	GetTextExtentPoint32W(dc, text, n, &ext);
	int extra = width - ext.cx;
	// lpDx 是「相邻两字原点的距离」= 原字距 + 均分的余量（余数给前几个间隙），最后一项无用
	std::vector<int> dx(n, 0);
	int prev = 0;
	for (int i = 0; i + 1 < n; i++)
	{
		SIZE part = {};
		GetTextExtentPoint32W(dc, text, i + 1, &part);
		dx[i] = (part.cx - prev) + extra / (n - 1) + ((extra % (n - 1)) > i ? 1 : 0);
		prev = part.cx;
	}
	TEXTMETRICW tm = {};
	GetTextMetricsW(dc, &tm);
	int y = cell.top + ((cell.bottom - cell.top) - (int)tm.tmHeight) / 2;
	ExtTextOutW(dc, cell.left, y, 0, nullptr, text, n, n > 1 ? dx.data() : nullptr);
	SelectObject(dc, old);
}

void DrawAboutPanel(HDC dc)
{
	RECT p = AboutPanelRect();
	// 跟下拉同一套浮层配色：底 panel、边框 border、正文 text，主题一切就跟着变；只有品牌橙和二维码不动
	Fill(dc, p, g_theme.panel);
	Frame(dc, p, g_theme.border);

	RECT brand = AboutLineRect(0);
	RECT line = AboutLineRect(1);
	TextFillWidth(dc, L"ClassRonin", brand, RGB(255, 138, 61), AboutFont(dc, 0));
	TextFillWidth(dc, L"请我喝杯咖啡", line, g_theme.text, AboutFont(dc, 1));

	RECT qr = { line.left, line.bottom + S(10), line.right, line.bottom + S(10) + AboutContentWidth() };

	// 二维码只解一次，之后一直是同一块 DIB：200×200 直接 1:1 贴，DPI 放大也走最近邻（块边缘不糊）
	EnsureQrBitmap(dc);
	if (s_qrBitmap)
	{
		HDC mem = CreateCompatibleDC(dc);
		HGDIOBJ old = SelectObject(mem, s_qrBitmap);
		int oldMode = SetStretchBltMode(dc, COLORONCOLOR);
		StretchBlt(dc, qr.left, qr.top, qr.right - qr.left, qr.bottom - qr.top,
			mem, 0, 0, ClassRonin::QRCode::Width, ClassRonin::QRCode::Height, SRCCOPY);
		SetStretchBltMode(dc, oldMode);
		SelectObject(mem, old);
		DeleteDC(mem);
	}
	else
	{
		Fill(dc, qr, RGB(255, 255, 255));
		Frame(dc, qr, RGB(90, 90, 90));
	}
}

static void DrawLeftPanel(HDC dc)
{
	RECT lp = LeftPanelRect();
	Fill(dc, lp, g_theme.panel);
	Frame(dc, lp, g_theme.border);

	RECT head = { lp.left + PadSize(), lp.top + S(8), lp.right - PadSize(), lp.top + S(8) + S(22) };
	{
		RECT name = head;
		name.right = head.left + (head.right - head.left) * 55 / 100;
		TextAt(dc, L"预览 · " + std::wstring(kRoles[g.roleIndex].label), name, g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
		RECT metrics = head;
		metrics.left = name.right;
		std::wstring info;
		if (g_canvas.valid())
		{
			info = std::to_wstring(g_canvas.width) + L"×" + std::to_wstring(g_canvas.height) +
				L" · " + std::to_wstring((int)g_canvas.frames.size()) + L" 帧";
			if (g_canvas.frames.size() > 1)
				info += L" · " + std::to_wstring(g_canvasFrame + 1) + L"/" + std::to_wstring((int)g_canvas.frames.size());
		}
		TextAt(dc, info, metrics, g_theme.textFaint, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
	Line(dc, head.left, head.bottom + S(4), head.right, head.bottom + S(4), g_theme.borderSoft);

	RECT preview = PreviewRect();
	Fill(dc, preview, g_theme.panelAlt);
	Frame(dc, preview, g_theme.borderSoft);

	if (g_canvas.valid())
	{
		DrawCanvasPreview(dc, preview);
		// 预览里能干的两件事，写在画布底下一条独立条带上（压在棋盘格上会看不清）
		int idx = (g.roleIndex >= 0 && g.roleIndex < kRoleCount) ? g.roleIndex : 0;
		RECT strip = { preview.left + 1, preview.bottom - S(20), preview.right - 1, preview.bottom - 1 };
		Fill(dc, strip, g_theme.panelAlt);
		Line(dc, strip.left, strip.top, strip.right, strip.top, g_theme.borderSoft);
		TextAt(dc, L"拖动移动（可拖出画布=裁断） · 滚轮等比缩放 "
			+ std::to_wstring((int)((g.outW < g.outH ? g.outW : g.outH) * g_roles[idx].assetScalePct / 100.0 + 0.5))
			+ L"px",
			strip, g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
	else
	{
		RECT center = preview;
		TextAt(dc, L"拖入图片素材，或用「文件 → 打开」", center, g_theme.textFaint, g_fontUI,
			DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
	}

	if (g.dropHover)
	{
		Fill(dc, preview, g_theme.hover);
		Frame(dc, preview, g_theme.accent);
		Frame(dc, { preview.left + S(2), preview.top + S(2), preview.right - S(2), preview.bottom - S(2) }, g_theme.accent);
		TextAt(dc, L"松开以载入素材", preview, g_theme.accent, g_fontBold,
			DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
	}

	RECT status = StatusLineRect();
	Fill(dc, status, g_theme.statusBg);
	Frame(dc, status, g_theme.borderSoft);
	TextAt(dc, g.status, status, g.statusError ? g_theme.danger : g_theme.textDim, g_fontSmall,
		DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// 中栏每行左侧的图标 = 该槽位**真正的系统光标形状**（手 / I 字 / 沙漏 / 双向箭头 …），
// 不用通用小箭头糊弄：一眼能认出哪一行是「手指」。
// 取图用 LoadImage(NULL, MAKEINTRESOURCE(OCR 值), IMAGE_CURSOR)；LoadImage 返回的是共享句柄，
// 只拿来画，绝不 DestroyCursor，也绝不交给 SetSystemCursor。
static const int kRoleOcr[17] = {
	32512,  // Arrow         OCX OCR_NORMAL
	32650,  // AppStarting   OCR_APPSTARTING
	32514,  // Wait          OCR_WAIT
	32513,  // IBeam         OCR_IBEAM
	32644,  // SizeWE        OCR_SIZEWE
	32645,  // SizeNS        OCR_SIZENS
	32642,  // SizeNWSE      OCR_SIZENWSE
	32643,  // SizeNESW      OCR_SIZENESW
	32646,  // SizeAll       OCR_SIZEALL
	32649,  // Hand          OCR_HAND（手指/链接选择）
	32648,  // No            OCR_NO
	0,      // NWPen         无槽位
	32515,  // Crosshair     OCR_CROSS
	32516,  // UpArrow       OCR_UP
	32651,  // Help          OCR_HELP
	32671,  // Pin           OCR_PIN
	0,      // Person        无槽位
};

static HCURSOR s_roleIcon[17] = {};

static bool s_roleIconLoaded = false;

// 系统光标换了（应用 / 恢复 / 清除）就重取一次，否则行图标会一直停在旧样子
void ResetRoleIconCache()
{
	for (int i = 0; i < 17; i++) s_roleIcon[i] = nullptr;
	s_roleIconLoaded = false;
}

static void DrawRoleIcon(HDC dc, int index, const RECT& box, COLORREF ink)
{
	if (!s_roleIconLoaded)
	{
		for (int i = 0; i < 17; i++)
		{
			HCURSOR h = nullptr;
			if (kRoleOcr[i] > 0)
				h = (HCURSOR)LoadImageW(nullptr, MAKEINTRESOURCEW(kRoleOcr[i]), IMAGE_CURSOR, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
			s_roleIcon[i] = h;
		}
		s_roleIconLoaded = true;
	}
	HCURSOR h = (index >= 0 && index < 17) ? s_roleIcon[index] : nullptr;
	if (!h)
	{
		DrawArrowGlyph(dc, box, ink, ink);   // 手写笔 / 人员 没有 OCR 槽位，退回小箭头
		return;
	}
	int w = box.right - box.left;
	int hgt = box.bottom - box.top;
	// 底衬用中灰：系统光标是「白体 + 黑描边」的双色图，白底会把 I 字吃没、深底会把黑边吃没，只有中灰两头都看得见
	Fill(dc, box, RGB(0x45, 0x45, 0x45));
	Frame(dc, box, g_theme.borderSoft);
	// I 字（OCR_IBEAM）只有 1–2px 细笔画：32px 缩到 20px 会被采样抹掉、整条消失。
	// 这种细笔画自己画（1px 竖线 + 上下横帽），其余一律用系统原图，最近邻缩放，不糊。
	if (kRoleOcr[index] == 32513)
	{
		int cx = (box.left + box.right) / 2;
		int top = box.top + S(3);
		int bottom = box.bottom - S(3);
		COLORREF bar = g_theme.text;
		Fill(dc, { cx - 1, top, cx + 1, bottom }, bar);
		Fill(dc, { cx - S(3), top, cx + S(3), top + 1 }, bar);
		Fill(dc, { cx - S(3), bottom - 1, cx + S(3), bottom }, bar);
		return;
	}
	// 最近邻缩放：细笔画用半调缩放会糊掉
	int oldMode = SetStretchBltMode(dc, COLORONCOLOR);
	DrawIconEx(dc, box.left, box.top, (HICON)h, w, hgt, 0, nullptr, DI_NORMAL);
	SetStretchBltMode(dc, oldMode);
}

static void DrawMiddlePanel(HDC dc)
{
	RECT mp = MiddlePanelRect();
	Fill(dc, mp, g_theme.panel);
	Frame(dc, mp, g_theme.border);

	RECT head = { mp.left + PadSize(), mp.top + S(8), mp.right - PadSize(), mp.top + S(8) + S(22) };
	TextAt(dc, L"光标类型", head, g_theme.textDim, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

	for (int i = 0; i < kRoleCount; i++)
	{
		RECT rc = RoleRowRect(i);
		bool selected = g.roleIndex == i;
		if (selected) Fill(dc, rc, g_theme.pressed);
		else if (g.hoverRoleRow == i) Fill(dc, rc, g_theme.hover);
		if (selected) Fill(dc, { rc.left, rc.top + S(2), rc.left + S(2), rc.bottom - S(2) }, g_theme.accent);

		int glyphSize = S(20);
		RECT glyph = { rc.left + S(9), (rc.top + rc.bottom - glyphSize) / 2, rc.left + S(9) + glyphSize, (rc.top + rc.bottom - glyphSize) / 2 + glyphSize };
		DrawRoleIcon(dc, i, glyph, selected ? g_theme.text : g_theme.textDim);

		RECT label = { glyph.right + S(8), rc.top, rc.right - S(64), rc.bottom };
		TextAt(dc, kRoles[i].label, label, selected ? g_theme.text : (kRoles[i].cold ? g_theme.textDim : g_theme.text),
			g_fontUI, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);

		RECT state = { rc.right - S(62), rc.top, rc.right - S(8), rc.bottom };
		bool configured = g_roles[i].configured;
		TextAt(dc, configured ? L"已配置" : L"未配置", state,
			configured ? g_theme.accent : g_theme.textFaint, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
	}
}

static void DrawLockGlyph(HDC dc, const RECT& rc, bool locked, bool hovered, bool enabled = true)
{
	Fill(dc, rc, (hovered && enabled) ? g_theme.hover : g_theme.panelAlt);
	Frame(dc, rc, g_theme.border);
	// 灰锁 = 状态说明，不是按钮：不亮、不响应悬停
	COLORREF ink = !enabled ? g_theme.textFaint : (locked ? g_theme.accent : g_theme.textDim);
	int cx = (rc.left + rc.right) / 2;
	int cy = (rc.top + rc.bottom) / 2;
	Frame(dc, { cx - S(6), cy - S(6), cx + S(6), cy - S(6) + S(9) }, ink);
	Line(dc, cx - S(3), cy - S(6), cx - S(3), cy - S(9), ink);
	Line(dc, cx, cy - S(6), cx, cy - S(9), ink);
	Line(dc, cx + S(3), cy - S(6), cx + S(3), cy - S(9), ink);
	Line(dc, cx - S(3), cy - S(9), cx + S(3), cy - S(9), ink);
}

static void DrawEditBox(HDC dc, const RECT& rc, int field, int value, const wchar_t* placeholder = nullptr)
{
	bool active = g.editField == field;
	bool hovered = g.hoverEdit == field;
	Fill(dc, rc, active ? g_theme.panel : (hovered ? g_theme.hover : g_theme.panelAlt));
	Frame(dc, rc, active ? g_theme.accent : g_theme.border);

	// value < 0 = 自动：显示灰字占位（素材「自动」、距箭头「自动」）
	bool autoValue = value < 0;
	std::wstring shown = autoValue ? (placeholder ? placeholder : L"") : std::to_wstring(value);
	if (active) shown = g.editBuffer;
	COLORREF ink = autoValue ? g_theme.textDim : g_theme.text;
	RECT text = { rc.left + S(8), rc.top, rc.right - S(26), rc.bottom };
	int len = (int)shown.size();

	int selA = g.editSelAnchor, selB = g.editSelCaret;
	if (selA > len) selA = len;
	if (selB > len) selB = len;
	if (selA > selB) { int t = selA; selA = selB; selB = t; }

	// 选中的一段反白：这就是「拖左右多选数字」看得见的证据
	int xA = text.left + (selA == 0 ? 0 : TextWidth(dc, g_fontUI, shown.substr(0, (size_t)selA)));
	int xB = text.left + (selB == 0 ? 0 : TextWidth(dc, g_fontUI, shown.substr(0, (size_t)selB)));
	if (active && selA != selB)
		Fill(dc, { xA, rc.top + S(4), xB, rc.bottom - S(4) }, g_theme.accent);

	if (selA != selB)
	{
		RECT r1 = text; r1.right = xA;
		TextAt(dc, shown.substr(0, (size_t)selA), r1, g_theme.text, g_fontUI,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
		RECT r2 = { xA, rc.top, xB, rc.bottom };
		TextAt(dc, shown.substr((size_t)selA, (size_t)(selB - selA)), r2, RGB(255, 255, 255), g_fontUI,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
		RECT r3 = text; r3.left = xB;
		TextAt(dc, shown.substr((size_t)selB), r3, ink, g_fontUI,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	}
	else
	{
		TextAt(dc, shown, text, ink, g_fontUI, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	}

	if (active && g.caretOn)
	{
		// 插入符 2px 宽、全高，落在选区活动端；有选区时先不闪，避免和反白打架
		int caretIdx = active ? (g.editSelCaret > len ? len : g.editSelCaret) : len;
		int cx = text.left + (caretIdx == 0 ? 0 : TextWidth(dc, g_fontUI, shown.substr(0, (size_t)caretIdx))) + S(1);
		if (cx > rc.right - S(28)) cx = rc.right - S(28);
		if (selA == selB)
			Fill(dc, { cx, rc.top + S(5), cx + S(2), rc.bottom - S(5) }, g_theme.accent);
	}

	RECT unit = { rc.right - S(26), rc.top, rc.right - S(6), rc.bottom };
	TextAt(dc, L"px", unit, g_theme.textFaint, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
}

static void DrawToggle(HDC dc, const RECT& rc, const std::wstring& label, bool active, bool hovered)
{
	Fill(dc, rc, active ? g_theme.pressed : (hovered ? g_theme.hover : g_theme.panelAlt));
	Frame(dc, rc, active ? g_theme.accent : g_theme.border);
	TextAt(dc, label, rc, active ? g_theme.text : g_theme.textDim, g_fontUI,
		DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void DrawGroupHead(HDC dc, const RECT& group, const std::wstring& label)
{
	RECT head = { group.left, group.top, group.right, group.top + S(20) };
	TextAt(dc, label, head, g_theme.textDim, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
}

// 勾选行：方块 14px + 文案，整行都可点
static void DrawCheck(HDC dc, const RECT& rc, const std::wstring& label, bool checked, bool hovered)
{
	if (hovered) Fill(dc, rc, g_theme.hover);
	int box = S(14);
	RECT mark = { rc.left, (rc.top + rc.bottom - box) / 2, rc.left + box, (rc.top + rc.bottom + box) / 2 };
	Fill(dc, mark, checked ? g_theme.accent : g_theme.panelAlt);
	Frame(dc, mark, g_theme.border);
	if (checked)
	{
		Line(dc, mark.left + S(3), (mark.top + mark.bottom) / 2, mark.left + S(6), mark.bottom - S(4), RGB(255, 255, 255));
		Line(dc, mark.left + S(6), mark.bottom - S(4), mark.right - S(3), mark.top + S(4), RGB(255, 255, 255));
	}
	RECT text = { mark.right + S(8), rc.top, rc.right, rc.bottom };
	TextAt(dc, label, text, g_theme.textDim, g_fontSmall,
		DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void DrawRightPanel(HDC dc)
{
	RECT rp = RightPanelRect();
	Fill(dc, rp, g_theme.panel);
	Frame(dc, rp, g_theme.border);

	RoleState& role = CurRole();

	// 尺寸（系统光标强制正方形）
	RECT sg = SizeGroupRect();
	DrawGroupHead(dc, sg, L"尺寸");
	DrawEditBox(dc, WidthEditRect(), 1, g.outW);
	DrawLockGlyph(dc, SizeLockRect(), true, false, false);   // 灰锁：长宽恒等，不可解

	// 15 档滑杆：档位就是像素（32 + 16×n），拖动即时改画布并重合成
	{
		RECT tr = SizeSliderRect();
		int cy = (tr.top + tr.bottom) / 2;
		int step = SliderStepForSize(g.outW);
		int knobX = SliderKnobX(tr, step);
		Line(dc, tr.left, cy, tr.right, cy, g_theme.border);                 // 轨道
		Line(dc, tr.left, cy, knobX, cy, g_theme.accent);                    // 已选段
		for (int i = 0; i < SliderStepCount(); i++)
		{
			int x = SliderKnobX(tr, i);
			Line(dc, x, cy - S(4), x, cy + S(4), g_theme.textFaint);         // 刻度
		}
		int sys = SystemCursorSizePx();                                     // 系统档位参照（浅色短竖线）
		if (sys >= 32 && sys != g.outW)
			Line(dc, SliderKnobX(tr, SliderStepForSize(sys)), cy - S(9), SliderKnobX(tr, SliderStepForSize(sys)), cy - S(5), g_theme.textDim);
		Fill(dc, { knobX - S(4), cy - S(8), knobX + S(4), cy + S(8) }, g_theme.accent);
		Frame(dc, { knobX - S(4), cy - S(8), knobX + S(4), cy + S(8) }, g_theme.accentHover);
		RECT vr = SizeSliderValueRect();
		TextAt(dc, std::to_wstring(step + 1) + L" 档 · " + std::to_wstring(g.outW) + L"px",
			vr, g_theme.textDim, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	// 系统「鼠标指针大小」：跳系统设置那一档，比我们自己做缩放靠谱得多
	{
		RECT sb = SystemSizeBtnRect();
		if (g.hoverSysSize) Fill(dc, sb, g_theme.hover);
		TextAt(dc, L"打开系统「鼠标指针大小」设置…", sb, g_theme.accent, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	// 「指针 1–15 档」整行已删除：画布不再跟系统档位联动，尺寸只认上面这个框

	// 素材用途
	RECT ug = UseGroupRect();
	DrawGroupHead(dc, ug, L"素材用途（拖入时归入该槽）");
	DrawToggle(dc, UseBgRect(), L"背景", role.assetUse == 0, g.hoverUse == 1);
	DrawToggle(dc, UseAnimRect(), L"旁侧动画", role.assetUse == 1, g.hoverUse == 2);

	// 层序：默认动画盖在箭头上（箭头在背后）
	RECT lc = LayerCheckRect();
	if (g.hoverLayer) Fill(dc, lc, g_theme.hover);
	int box = S(14);
	RECT mark = { lc.left, (lc.top + lc.bottom - box) / 2, lc.left + box, (lc.top + lc.bottom + box) / 2 };
	Fill(dc, mark, role.animInFront ? g_theme.accent : g_theme.panelAlt);
	Frame(dc, mark, g_theme.border);
	if (role.animInFront)
		Line(dc, mark.left + S(3), (mark.top + mark.bottom) / 2, mark.left + S(6), mark.bottom - S(4), RGB(255, 255, 255));
		Line(dc, mark.left + S(6), mark.bottom - S(4), mark.right - S(3), mark.top + S(4), RGB(255, 255, 255));
	RECT lcText = { mark.right + S(8), lc.top, lc.right, lc.bottom };
	TextAt(dc, L"动画盖在箭头上（箭头在背后）", lcText, g_theme.textDim, g_fontSmall,
		DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);

	// 素材尺寸：素材长边的绝对像素，跟画布/档位无关；位置直接在预览里拖
	RECT sc = ScaleGroupRect();
	DrawGroupHead(dc, sc, L"素材尺寸（px）");
	{
		RECT l1 = { sc.left, sc.top + S(22), sc.left + S(60), sc.top + S(22) + S(26) };
		TextAt(dc, L"素材尺寸", l1, g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
	DrawEditBox(dc, ScaleEditRect(), 3, role.assetPx > 0 ? role.assetPx : -1, L"自动");

	// 箭头来源
	RECT ar = ArrowGroupRect();
	DrawGroupHead(dc, ar, L"箭头来源");
	DrawToggle(dc, ArrowBuiltinRect(), L"内置", !role.useAssetAsArrow, g.hoverArrowBtn == 1);
	DrawToggle(dc, ArrowAssetRect(), L"素材", role.useAssetAsArrow, g.hoverArrowBtn == 2);

	// 「形态1档」行已删除：箭头恒为画布短边 0.375×0.625，用户在界面上没有可调的形态尺寸

	// 清除
	RECT clear = ClearAssetRect();
	Fill(dc, clear, g.hoverClear ? g_theme.hover : g_theme.panelAlt);
	Frame(dc, clear, g_theme.border);
	TextAt(dc, L"清除该类型素材", clear, g_theme.textDim, g_fontUI,
		DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);

	// 素材清单
	RECT list = { rp.left + PadSize(), ArrowGroupRect().bottom + S(12), rp.right - PadSize(), clear.top - S(10) };
	std::wstring bgText = role.backgroundPath.empty() ? L"背景：未设置" : L"背景：" + role.backgroundPath.substr(role.backgroundPath.find_last_of(L'\\') + 1);
	std::wstring animText = role.animationPath.empty() ? L"旁侧动画：未设置" : L"旁侧动画：" + role.animationPath.substr(role.animationPath.find_last_of(L'\\') + 1);
	std::wstring arrowText = role.arrowPath.empty() ? L"箭头素材：未设置" : L"箭头素材：" + role.arrowPath.substr(role.arrowPath.find_last_of(L'\\') + 1);
	int lineH = S(17);
	RECT l1 = { list.left, list.top, list.right, list.top + lineH };
	RECT l2 = { list.left, list.top + lineH, list.right, list.top + lineH * 2 };
	RECT l3 = { list.left, list.top + lineH * 2, list.right, list.top + lineH * 3 };
	// 窗口缩到最小（900×700）时右栏会挤，能画几行就画几行，不要整块消失
	int lines = (list.bottom - list.top) / lineH;
	if (lines >= 1)
		TextAt(dc, bgText, l1, role.backgroundPath.empty() ? g_theme.textFaint : g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	if (lines >= 2)
		TextAt(dc, animText, l2, role.animationPath.empty() ? g_theme.textFaint : g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	if (lines >= 3)
		TextAt(dc, arrowText, l3, role.arrowPath.empty() ? g_theme.textFaint : g_theme.textDim, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	// 「忙碌（箭头+动画）」写的是 AppStarting 槽位：只在程序启动/忙碌时出现，配了它平常的箭头不会变
	RECT note = { list.left, list.top + lineH * 4, list.right, list.top + lineH * 5 };
	if (g.roleIndex == 1 && list.bottom - list.top >= lineH * 5)
	{
		TextAt(dc, L"只在程序启动/忙碌时显示，平常箭头请配「箭头」", note, g_theme.textFaint, g_fontSmall,
			DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
}

static void DrawBottomBar(HDC dc)
{
	RECT br = BottomRect();
	Fill(dc, br, g_theme.bg);
	Line(dc, br.left, br.top, br.right, br.top, g_theme.border);

	DrawButtons(dc, BottomButtonRect(3), L"关闭", false, g.hoverBottomBtn == 3, false);
	DrawButtons(dc, BottomButtonRect(2), L"应用", true, g.hoverBottomBtn == 2, false);
	DrawButtons(dc, BottomButtonRect(1), L"恢复默认", false, g.hoverBottomBtn == 1, false);
	DrawButtons(dc, BottomButtonRect(4), L"整套应用", false, g.hoverBottomBtn == 4, false);
	DrawButtons(dc, BottomButtonRect(5), L"整套清除", false, g.hoverBottomBtn == 5, false);

	RECT info = { br.left + PadSize(), br.top, BottomButtonRect(5).left - S(16), br.bottom };
	TextAt(dc, L"应用会写入 HKCU\\Control Panel\\Cursors 并立即生效", info, g_theme.textFaint, g_fontSmall,
		DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void DrawMenuDrop(HDC dc)
{
	if (g.openMenu < 0) return;
	int count = MenuDropItemCount(g.openMenu);
	if (count <= 0) return;

	RECT drop = MenuDropRect();
	Fill(dc, drop, g_theme.panel);
	Frame(dc, drop, g_theme.border);

	if (g.openMenu == 1)
	{
		// 主题：两项，当前主题左边打勾，点了立即换、下拉收起
		const wchar_t* labels[2] = { L"浅色", L"深色" };
		bool checkedItem[2] = { !g.dark, g.dark };
		for (int i = 0; i < 2; i++)
		{
			RECT item = MenuItemRect(i);
			if (g.hoverMenuItem == i) Fill(dc, item, g_theme.hover);
			if (checkedItem[i])
			{
				int cx = item.left + S(16);
				int cy = (item.top + item.bottom) / 2;
				Line(dc, cx - S(4), cy, cx - S(1), cy + S(3), g_theme.accent);
				Line(dc, cx - S(1), cy + S(3), cx + S(4), cy - S(4), g_theme.accent);
			}
			RECT text = { item.left + S(28), item.top, item.right - S(10), item.bottom };
			TextAt(dc, labels[i], text, g_theme.text, g_fontUI,
				DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
		}
		return;
	}

	RECT item = MenuItemRect(0);
	if (g.hoverMenuItem == 0) Fill(dc, item, g_theme.hover);
	RECT text = { item.left + S(12), item.top, item.right - S(56), item.bottom };
	TextAt(dc, L"打开…", text, g_theme.text, g_fontUI, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	RECT accel = { item.right - S(56), item.top, item.right - S(12), item.bottom };
	TextAt(dc, L"Ctrl+O", accel, g_theme.textFaint, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
}

void DrawFrame(HDC dc)
{
	RECT rc = ClientRect();
	Fill(dc, rc, g_theme.bg);

	DrawTitleBar(dc);
	DrawMenuBar(dc);
	DrawLeftPanel(dc);
	DrawMiddlePanel(dc);
	DrawRightPanel(dc);
	DrawBottomBar(dc);
	DrawMenuDrop(dc);
	// 设置面板是独立子窗口，不画在主窗口上（主窗口因此不会被遮罩）
	if (g.showAbout) DrawAboutPanel(dc);
}

// ---------------------------------------------------------------- 状态与主题

void OnPaint(HWND hwnd)
{
	PAINTSTRUCT ps = {};
	HDC target = BeginPaint(hwnd, &ps);

	// 与 Excel 基线一致：脏区只决定绘制多少，不决定绘制什么；整帧一次 blit。
	RECT area = ps.rcPaint;
	RECT client = {};
	GetClientRect(hwnd, &client);
	if (area.right <= area.left || area.bottom <= area.top) area = client;

	if (area.right > area.left && area.bottom > area.top)
	{
		HDC dc = s_surface.Begin(target, area);
		if (dc) DrawFrame(dc);
		s_surface.End(target);
	}
	EndPaint(hwnd, &ps);
}

// ---------------------------------------------------------------- 预览
// ---------------------------------------------------------------- 预览
void DrawCanvasPreview(HDC dc, const RECT& rc)
{
	if (!g_canvas.valid()) return;
	int frameIndex = g_canvasFrame;
	if (frameIndex < 0 || frameIndex >= (int)g_canvas.frames.size()) frameIndex = 0;
	const CanvasFrame& frame = g_canvas.frames[frameIndex];

	int boxW = rc.right - rc.left;
	int boxH = rc.bottom - rc.top;
	if (boxW <= 0 || boxH <= 0) return;

	// 小画布用整数倍放大，保证像素边界清晰；公式只此一份（ui_layout.PreviewZoom），拖动反算用它才不会跑偏
	double zoom = PreviewZoom(rc);
	int drawW = (int)(g_canvas.width * zoom + 0.5);
	int drawH = (int)(g_canvas.height * zoom + 0.5);
	if (drawW < 1) drawW = 1;
	if (drawH < 1) drawH = 1;
	int x = rc.left + (boxW - drawW) / 2;
	int y = rc.top + (boxH - drawH) / 2;

	BITMAPINFO bi = {};
	bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bi.bmiHeader.biWidth = g_canvas.width;
	bi.bmiHeader.biHeight = -g_canvas.height;
	bi.bmiHeader.biPlanes = 1;
	bi.bmiHeader.biBitCount = 32;
	bi.bmiHeader.biCompression = BI_RGB;

	void* bits = nullptr;
	HDC mem = CreateCompatibleDC(dc);
	HBITMAP bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	if (!mem || !bitmap)
	{
		if (bitmap) DeleteObject(bitmap);
		if (mem) DeleteDC(mem);
		return;
	}
	// 透明格只画在画布框内：外面是面板底色，边界才看得清（整块面板铺格会看成一块破洞）
	// 浅色主题用 #F4F4F4/#D2D2D2：光标白芯是接近纯白的，格子若也用近白，放大后就只剩一圈黑边
	RECT canvasRect = { x, y, x + drawW, y + drawH };
	// 格子边长跟着放大倍数走：固定 8px 在 1300% 下比一个光标像素还小，会看成一片噪点
	int cell = drawW / 16;
	if (cell < 10) cell = 10;
	DrawChecker(dc, canvasRect, cell, g.dark ? RGB(52, 52, 52) : RGB(244, 244, 244),
		g.dark ? RGB(44, 44, 44) : RGB(210, 210, 210));

	BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
	HGDIOBJ old = SelectObject(mem, bitmap);
	{
		// 一律先缩放到目标尺寸再 1:1 贴：AlphaBlend 自己做缩放会插值，
		// 缩小（大画布塞进预览）时整块糊成一片——这正是「拖一下箭头和猪头都糊」的来源。
		BITMAPINFO bi2 = bi;
		bi2.bmiHeader.biWidth = drawW;
		bi2.bmiHeader.biHeight = -drawH;
		void* big = nullptr;
		HBITMAP bigBitmap = CreateDIBSection(dc, &bi2, DIB_RGB_COLORS, &big, nullptr, 0);
		if (bigBitmap && big)
		{
			std::vector<uint8_t> scaled;
			if (drawW == g_canvas.width && drawH == g_canvas.height)
				memcpy(big, frame.bgra.data(), frame.bgra.size());
			else if (ScaleAsset(frame.bgra.data(), g_canvas.width, g_canvas.height, drawW, drawH, scaled))
				memcpy(big, scaled.data(), scaled.size());
			HGDIOBJ oldBig = SelectObject(mem, bigBitmap);
			AlphaBlend(dc, x, y, drawW, drawH, mem, 0, 0, drawW, drawH, blend);
			SelectObject(mem, oldBig);
			DeleteObject(bigBitmap);
		}
		else if (bigBitmap)
		{
			DeleteObject(bigBitmap);
		}
	}

	SelectObject(mem, old);
	DeleteObject(bitmap);
	DeleteDC(mem);

	// 画布边界 + 热区标记
	Frame(dc, canvasRect, g_theme.border);

	// 预览落点回填：四角缩放要把屏幕点反算回画布坐标（命中区在 p6 里判）
	g_previewX = x;
	g_previewY = y;
	g_previewZoom = zoom;

	// 素材范围虚线框：透明边缘的素材在棋盘格上看不出边界，拖拽时也说不清「这块是不是素材」
	if (g_assetBoxW > 0 && g_assetBoxH > 0)
	{
		RECT ar = {
			x + (int)(g_assetBoxX * zoom),
			y + (int)(g_assetBoxY * zoom),
			x + (int)((g_assetBoxX + g_assetBoxW) * zoom),
			y + (int)((g_assetBoxY + g_assetBoxH) * zoom)
		};
		if (ar.right > ar.left + 2 && ar.bottom > ar.top + 2)
		{
			// 拖拽中改画实线：手一按上去就知道「抓住的是这块」，松手回虚线
			if (g.dragAsset || g.dragResize) Frame(dc, ar, g_theme.accent);
			else DrawDashedRect(dc, ar, g_theme.accent);

			// 四角 L 形角标（各 S(10)、1px）：和 GIMP 裁剪工具一个画法，不用实心方块。
			// 框在屏幕上太小（任一边 < 3×命中区）时不画——那时四角本来也不接管，整块直接拖。
			int hw = S(10);
			int arm = S(36);
			if (ar.right - ar.left >= arm && ar.bottom - ar.top >= arm)
			{
				// 角标用正文色（深色主题白、浅色主题近黑）：和蓝色虚线圈分开，
				// 否则 1px 白线压在同色虚线上，等于没画（1:1 下根本看不出来）
				COLORREF cc = g_theme.text;
				// 左上
				Line(dc, ar.left, ar.top, ar.left + hw, ar.top, cc);
				Line(dc, ar.left, ar.top, ar.left, ar.top + hw, cc);
				// 右上
				Line(dc, ar.right - hw, ar.top, ar.right, ar.top, cc);
				Line(dc, ar.right, ar.top, ar.right, ar.top + hw, cc);
				// 左下
				Line(dc, ar.left, ar.bottom, ar.left + hw, ar.bottom, cc);
				Line(dc, ar.left, ar.bottom - hw, ar.left, ar.bottom, cc);
				// 右下
				Line(dc, ar.right - hw, ar.bottom, ar.right, ar.bottom, cc);
				Line(dc, ar.right, ar.bottom - hw, ar.right, ar.bottom, cc);
			}
		}
	}
	int hx = x + (int)(g_canvas.hotspotX * zoom);
	int hy = y + (int)(g_canvas.hotspotY * zoom);
	Line(dc, hx - S(3), hy, hx + S(3), hy, g_theme.accent);
	Line(dc, hx, hy - S(3), hx, hy + S(3), g_theme.accent);

	wchar_t zoomText[32] = {};
	swprintf_s(zoomText, L"%d%%", (int)(zoom * 100));
	RECT label = { rc.left + S(4), rc.bottom - S(18), rc.left + S(60), rc.bottom - S(2) };
	TextAt(dc, zoomText, label, g_theme.textFaint, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
	RECT dims = { rc.right - S(110), rc.bottom - S(18), rc.right - S(4), rc.bottom - S(2) };
	TextAt(dc, std::to_wstring(g_canvas.width) + L"×" + std::to_wstring(g_canvas.height), dims,
		g_theme.textFaint, g_fontSmall, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
}

// 系统光标换过 → 行图标缓存作废（命令层通过 g_cursorsChanged 喊，不直接认识本模块）
static void OnCursorsChanged()
{
	for (int i = 0; i < 17; i++) s_roleIcon[i] = nullptr;
	s_roleIconLoaded = false;
}

void InitPaintHooks()
{
	g_cursorsChanged = OnCursorsChanged;
}

void ReleasePaintResources()
{
	if (s_surface.bitmap) s_surface.Release();
	if (s_qrBitmap) { DeleteObject(s_qrBitmap); s_qrBitmap = nullptr; s_qrBits = nullptr; }
	if (s_titleIcon) { DestroyIcon(s_titleIcon); s_titleIcon = nullptr; s_titleIconPx = 0; }
	for (int i = 0; i < 2; i++)
		if (s_fontAbout[i]) { DeleteObject(s_fontAbout[i]); s_fontAbout[i] = nullptr; s_fontAboutPx[i] = 0; }
	// 行图标是 LR_SHARED 的系统句柄，不归我们销毁；只丢引用
	for (int i = 0; i < 17; i++) s_roleIcon[i] = nullptr;
	s_roleIconLoaded = false;
}
