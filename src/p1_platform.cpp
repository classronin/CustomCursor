// p1_platform.cpp - 缩放、主题、字体、双缓冲表面、配置与数据目录。
#include "core.h"
#include <shlwapi.h>
#include <shlobj.h>
#include <shellapi.h>

#pragma comment(lib, "shlwapi.lib")

Theme g_theme = {};
HFONT g_fontUI = nullptr;
HFONT g_fontSmall = nullptr;
HFONT g_fontBold = nullptr;
HFONT g_fontTitle = nullptr;

const CursorRole kRoles[] =
{
	{ L"Arrow",       L"箭头",             0, false },
	{ L"AppStarting", L"忙碌（箭头+动画）", 0, false },
	{ L"Wait",        L"等待",             4, false },
	{ L"IBeam",       L"文本选择",         4, false },
	{ L"SizeWE",      L"水平调整",         4, false },
	{ L"SizeNS",      L"垂直调整",         4, false },
	{ L"SizeNWSE",    L"左上-右下调整",    4, false },
	{ L"SizeNESW",    L"右上-左下调整",    4, false },
	{ L"SizeAll",     L"移动",             4, false },
	{ L"Hand",        L"链接选择",         0, false },
	{ L"No",          L"禁止",             4, false },
	{ L"NWPen",       L"手写笔",           0, false },
	{ L"Crosshair",   L"十字",             4, true  },
	{ L"UpArrow",     L"向上箭头",         0, true  },
	{ L"Help",        L"帮助选择",         0, true  },
	{ L"Pin",         L"定位",             0, true  },
	{ L"Person",      L"人员",             4, true  },
};
const int kRoleCount = (int)(sizeof(kRoles) / sizeof(kRoles[0]));

int S(int value)
{
	return MulDiv(value, g.scale, 100);
}

void ApplyTheme()
{
	if (g.dark)
	{
		g_theme.bg          = RGB(30, 30, 30);
		g_theme.panel       = RGB(40, 40, 40);
		g_theme.panelAlt    = RGB(48, 48, 48);
		g_theme.border      = RGB(74, 74, 74);
		g_theme.borderSoft  = RGB(58, 58, 58);
		g_theme.text        = RGB(232, 232, 232);
		g_theme.textDim     = RGB(158, 158, 158);
		g_theme.textFaint   = RGB(104, 104, 104);
		g_theme.hover       = RGB(62, 62, 62);
		g_theme.pressed     = RGB(22, 22, 22);
		g_theme.accent      = RGB(56, 138, 232);
		g_theme.accentHover = RGB(78, 156, 240);
		g_theme.accentPressed = RGB(40, 112, 196);
		g_theme.onAccent    = RGB(255, 255, 255);
		g_theme.statusBg    = RGB(36, 36, 36);
		g_theme.danger      = RGB(232, 96, 96);
	}
	else
	{
		g_theme.bg          = RGB(246, 246, 246);
		g_theme.panel       = RGB(255, 255, 255);
		g_theme.panelAlt    = RGB(250, 250, 250);
		g_theme.border      = RGB(210, 210, 210);
		g_theme.borderSoft  = RGB(228, 228, 228);
		g_theme.text        = RGB(32, 32, 32);
		g_theme.textDim     = RGB(112, 112, 112);
		g_theme.textFaint   = RGB(158, 158, 158);
		g_theme.hover       = RGB(232, 238, 246);
		g_theme.pressed     = RGB(212, 222, 234);
		g_theme.accent      = RGB(0, 116, 216);
		g_theme.accentHover = RGB(24, 136, 236);
		g_theme.accentPressed = RGB(0, 96, 184);
		g_theme.onAccent    = RGB(255, 255, 255);
		g_theme.statusBg    = RGB(240, 240, 240);
		g_theme.danger      = RGB(192, 48, 48);
	}
}

static HFONT MakeFont(int point, int weight, const wchar_t* face)
{
	LOGFONTW lf = {};
	lf.lfHeight = -MulDiv(point, g.dpi, 72);
	lf.lfWeight = weight;
	lf.lfCharSet = DEFAULT_CHARSET;
	lf.lfQuality = CLEARTYPE_QUALITY;
	lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
	wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
	return CreateFontIndirectW(&lf);
}

void ApplyFonts()
{
	if (g_fontUI) DeleteObject(g_fontUI);
	if (g_fontSmall) DeleteObject(g_fontSmall);
	if (g_fontBold) DeleteObject(g_fontBold);
	if (g_fontTitle) DeleteObject(g_fontTitle);
	g_fontUI    = MakeFont(9,  FW_NORMAL, L"Microsoft YaHei UI");
	g_fontSmall = MakeFont(8,  FW_NORMAL, L"Microsoft YaHei UI");
	g_fontBold  = MakeFont(9,  FW_SEMIBOLD, L"Microsoft YaHei UI");
	g_fontTitle = MakeFont(10, FW_SEMIBOLD, L"Microsoft YaHei UI");
}

void ReleaseFonts()
{
	HFONT fonts[4] = { g_fontUI, g_fontSmall, g_fontBold, g_fontTitle };
	for (HFONT f : fonts) if (f) DeleteObject(f);
	g_fontUI = g_fontSmall = g_fontBold = g_fontTitle = nullptr;
}

// ---------------------------------------------------------------- 双缓冲表面
HDC PaintSurface::Begin(HDC target, const RECT& rect)
{
	int w = rect.right - rect.left;
	int h = rect.bottom - rect.top;
	if (w <= 0 || h <= 0) return nullptr;
	if (!dc) dc = CreateCompatibleDC(target);
	if (!dc) return nullptr;
	if (!bitmap || width < w || height < h)
	{
		int newWidth = ((w + 255) / 256) * 256;
		int newHeight = ((h + 255) / 256) * 256;
		if (newWidth < width) newWidth = width;
		if (newHeight < height) newHeight = height;
		if (bitmap) { SelectObject(dc, oldBitmap); DeleteObject(bitmap); bitmap = nullptr; }
		bitmap = CreateCompatibleBitmap(target, newWidth, newHeight);
		if (!bitmap) return nullptr;
		oldBitmap = SelectObject(dc, bitmap);
		width = newWidth;
		height = newHeight;
	}
	area = rect;
	SaveDC(dc);
	SetViewportOrgEx(dc, -rect.left, -rect.top, nullptr);
	IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
	return dc;
}

void PaintSurface::End(HDC target)
{
	if (!dc) return;
	// 必须趁 viewport 还偏着 (-left,-top) 就把内容搬出去：先 RestoreDC 会把原点复位，
	// BitBlt 的源点 (area.left, area.top) 就落到错误的像素上 —— 局部重绘时整块图会整体斜移（预览一歪一歪）。
	BitBlt(target, area.left, area.top, area.right - area.left, area.bottom - area.top,
		dc, area.left, area.top, SRCCOPY);
	RestoreDC(dc, -1);
}

void PaintSurface::Release()
{
	if (dc)
	{
		if (bitmap) { SelectObject(dc, oldBitmap); DeleteObject(bitmap); bitmap = nullptr; }
		DeleteDC(dc);
		dc = nullptr;
	}
}

// ---------------------------------------------------------------- 数据目录
std::wstring AppDataDirectory()
{
	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring dir = exe;
	size_t slash = dir.find_last_of(L"\\/");
	if (slash != std::wstring::npos) dir.resize(slash + 1); else dir.clear();
	return dir + L"CustomCursorData";
}

std::wstring AppConfigPath() { return AppDataDirectory() + L"\\config.ini"; }

static bool EnsureDir(const std::wstring& path)
{
	if (CreateDirectoryW(path.c_str(), nullptr)) return true;
	return GetLastError() == ERROR_ALREADY_EXISTS;
}

bool EnsureAppDirectories()
{
	std::wstring root = AppDataDirectory();
	return EnsureDir(root)
		&& EnsureDir(root + L"\\backup")
		&& EnsureDir(root + L"\\backup\\originals")
		&& EnsureDir(root + L"\\assets")
		&& EnsureDir(root + L"\\cache");
}

// ---------------------------------------------------------------- 配置
static bool ReadIniInt(const std::wstring& body, const wchar_t* key, int& out)
{
	std::wstring needle = std::wstring(key) + L"=";
	size_t pos = body.find(needle);
	if (pos == std::wstring::npos) return false;
	pos += needle.size();
	int value = 0;
	bool any = false;
	while (pos < body.size() && body[pos] >= L'0' && body[pos] <= L'9')
	{
		value = value * 10 + (body[pos] - L'0');
		pos++; any = true;
		if (value > 100000) break;
	}
	if (!any) return false;
	out = value;
	return true;
}

static std::wstring ReadIniText(const std::wstring& body, const wchar_t* key)
{
	std::wstring needle = std::wstring(key) + L"=";
	size_t pos = body.find(needle);
	if (pos == std::wstring::npos) return L"";
	pos += needle.size();
	size_t end = body.find_first_of(L"\r\n", pos);
	if (end == std::wstring::npos) end = body.size();
	return body.substr(pos, end - pos);
}

void LoadConfig()
{
	// 系统指针基准读注册表 CursorBaseSize，不要读 SM_CXCURSOR：
	// 0x2029 改完尺寸后 SM_CXCURSOR 会一直卡在旧值（实测 base=256 时它仍报 32），
	// 只有注册表是准的。它同时决定「应用」时 Windows 按多少像素贴光标。
	int sysSize = PointerBaseSize();
	// 画布 = 我们「请求」的像素数：桌面光标是拿我们 LoadImage(g.outW) 的那张图直接贴，
	// 系统不缩放（实测 224 请求 → 桌面就 224×224）。SM_CXCURSOR 只影响「按它缩放」的程序，
	// 所以绝不拿它当画布，否则档位一调就被打回 32。
	if (sysSize < 16) sysSize = 32;
	if (sysSize > 256) sysSize = 256;
	g.effectiveCursorSize = GetSystemMetrics(SM_CXCURSOR);
	g.systemCursorSize = sysSize;   // 只记录，画布不再跟它联动（1–15 档已删除）

	HANDLE file = CreateFileW(AppConfigPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	std::string raw;
	char buffer[4096];
	DWORD read = 0;
	while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read > 0)
		raw.append(buffer, buffer + read);
	CloseHandle(file);
	if (raw.empty()) return;

	std::wstring body = std::wstring(raw.begin(), raw.end());

	std::wstring theme = ReadIniText(body, L"theme");
	if (!theme.empty()) g.dark = theme == L"dark";

	// 画布就是填过的那个数（默认 256，上限 256）；跟随系统档位早就废了
	int value = 0;
	if (ReadIniInt(body, L"outW", value)) g.outW = value;
	if (ReadIniInt(body, L"outH", value)) g.outH = value;
	if (ReadIniInt(body, L"role", value)) g.roleIndex = value;
	if (ReadIniInt(body, L"startup", value)) g.startupApplied = value != 0;

	if (g.roleIndex < 0 || g.roleIndex >= kRoleCount) g.roleIndex = 0;
	if (g.outW < 32) g.outW = 32;
	if (g.outW > 256) g.outW = 256;
	if (g.outH < 32) g.outH = 32;
	if (g.outH > 256) g.outH = 256;
	if (g.outW != g.outH) g.outW = g.outH = (g.outH > g.outW ? g.outH : g.outW);  // 系统光标只能是正方形
}

void SaveConfig()
{
	EnsureAppDirectories();
	HANDLE file = CreateFileW(AppConfigPath().c_str(), GENERIC_WRITE, 0, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;

	std::wstring text;
	text += L"; Custom Cursor 配置，由程序自动维护\r\n";
	text += L"theme=" + std::wstring(g.dark ? L"dark" : L"light") + L"\r\n";
	text += L"outW=" + std::to_wstring(g.outW) + L"\r\n";
	text += L"outH=" + std::to_wstring(g.outH) + L"\r\n";
	text += L"role=" + std::to_wstring(g.roleIndex) + L"\r\n";
	text += L"startup=" + std::wstring(g.startupApplied ? L"1" : L"0") + L"\r\n";

	std::string raw;
	for (wchar_t ch : text)
	{
		if (ch < 0x80) raw.push_back((char)ch);
		else raw.append("\xEF\xBF\xBD", 3);
	}

	DWORD written = 0;
	WriteFile(file, raw.data(), (DWORD)raw.size(), &written, nullptr);
	CloseHandle(file);
}

// ---------------------------------------------------------------- GDI 基础
void Fill(HDC dc, const RECT& rc, COLORREF color)
{
	HBRUSH brush = CreateSolidBrush(color);
	FillRect(dc, &rc, brush);
	DeleteObject(brush);
}

void Frame(HDC dc, const RECT& rc, COLORREF color)
{
	HBRUSH brush = CreateSolidBrush(color);
	FrameRect(dc, &rc, brush);
	DeleteObject(brush);
}

void Line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color)
{
	HPEN pen = CreatePen(PS_SOLID, 1, color);
	HGDIOBJ old = SelectObject(dc, pen);
	MoveToEx(dc, x1, y1, nullptr);
	LineTo(dc, x2, y2);
	SelectObject(dc, old);
	DeleteObject(pen);
}

void TextAt(HDC dc, const std::wstring& value, const RECT& rc, COLORREF color, HFONT font, UINT flags)
{
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, color);
	HGDIOBJ old = SelectObject(dc, font ? font : g_fontUI);
	RECT box = rc;
	DrawTextW(dc, value.c_str(), (int)value.size(), &box, flags);
	SelectObject(dc, old);
}

// 取这段文字的显示宽度（MS Shell 的 DT_CALCRECT 在自绘里不可靠，直接用 GDI 量）
int TextWidth(HDC dc, HFONT font, const std::wstring& text)
{
	HFONT old = (HFONT)SelectObject(dc, font);
	SIZE ext = {};
	GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &ext);
	SelectObject(dc, old);
	return (int)ext.cx;
}

void DrawChecker(HDC dc, const RECT& rc, int cell, COLORREF a, COLORREF b)
{
	for (int y = rc.top; y < rc.bottom; y += cell)
	{
		for (int x = rc.left; x < rc.right; x += cell)
		{
			RECT box = { x, y, x + cell, y + cell };
			if (box.right > rc.right) box.right = rc.right;
			if (box.bottom > rc.bottom) box.bottom = rc.bottom;
			bool odd = ((x - rc.left) / cell + (y - rc.top) / cell) & 1;
			Fill(dc, box, odd ? b : a);
		}
	}
}

// 虚线矩形（2px 实 / 3px 空）：素材边框要能看清，又不能和画布边框（实线）混成一回事
void DrawDashedRect(HDC dc, const RECT& rc, COLORREF color)
{
	const int dash = 3, gap = 3;
	for (int x = rc.left; x < rc.right; x += dash + gap)
	{
		int x2 = x + dash;
		if (x2 > rc.right) x2 = rc.right;
		Line(dc, x, rc.top, x2, rc.top, color);
		Line(dc, x, rc.bottom, x2, rc.bottom, color);
	}
	for (int y = rc.top; y < rc.bottom; y += dash + gap)
	{
		int y2 = y + dash;
		if (y2 > rc.bottom) y2 = rc.bottom;
		Line(dc, rc.left, y, rc.left, y2, color);
		Line(dc, rc.right, y, rc.right, y2, color);
	}
}

void DrawArrowGlyph(HDC dc, const RECT& rc, COLORREF fillColor, COLORREF edge)
{
	int w = rc.right - rc.left;
	int h = rc.bottom - rc.top;
	if (w < 6 || h < 6) return;
	POINT pts[7];
	pts[0] = { rc.left + w * 1 / 8,  rc.top + h * 1 / 8 };
	pts[1] = { rc.left + w * 1 / 8,  rc.top + h * 7 / 8 };
	pts[2] = { rc.left + w * 4 / 8,  rc.top + h * 6 / 8 };
	pts[3] = { rc.left + w * 6 / 8,  rc.top + h * 6 / 8 };
	pts[4] = { rc.left + w * 7 / 8,  rc.top + h * 5 / 8 };
	pts[5] = { rc.left + w * 45 / 100, rc.top + h * 32 / 100 };
	pts[6] = { rc.left + w * 7 / 8,  rc.top + h * 1 / 8 };

	HBRUSH brush = CreateSolidBrush(fillColor);
	HPEN pen = CreatePen(PS_SOLID, 1, edge);
	HGDIOBJ oldBrush = SelectObject(dc, brush);
	HGDIOBJ oldPen = SelectObject(dc, pen);
	Polygon(dc, pts, 7);
	SelectObject(dc, oldBrush);
	SelectObject(dc, oldPen);
	DeleteObject(brush);
	DeleteObject(pen);
}

void Invalid(RECT rc)
{
	if (g.hwnd) InvalidateRect(g.hwnd, &rc, FALSE);
}

// ---------------------------------------------------------------- 每角色状态持久化
RoleState g_roles[kMaxRoles];

static std::string Utf8FromWide(const std::wstring& text)
{
	if (text.empty()) return std::string();
	int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
	std::string out((size_t)size, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size, nullptr, nullptr);
	return out;
}

static std::wstring WideFromUtf8(const std::string& text)
{
	if (text.empty()) return std::wstring();
	int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
	std::wstring out((size_t)size, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size);
	return out;
}

static std::wstring RolesPath() { return AppDataDirectory() + L"\\roles.ini"; }

void SaveRoles()
{
	EnsureAppDirectories();
	std::string text = "; Custom Cursor per-role state\r\n";
	for (int i = 0; i < kRoleCount && i < kMaxRoles; i++)
	{
		RoleState& role = g_roles[i];
		if (role.backgroundPath.empty() && role.animationPath.empty() && role.arrowPath.empty() && !role.configured)
			continue;
		std::string prefix = "r" + std::to_string(i) + ".";
		auto putText = [&](const char* key, const std::wstring& value)
		{
			if (value.empty()) return;
			text += prefix + key + "=" + Utf8FromWide(value) + "\r\n";
		};
		auto putInt = [&](const char* key, int value)
		{
			text += prefix + key + "=" + std::to_string(value) + "\r\n";
		};
		putText("bg", role.backgroundPath);
		putText("anim", role.animationPath);
		putText("arrow", role.arrowPath);
		putInt("anchor", role.anchor);
		putInt("ox", role.offsetX);
		putInt("oy", role.offsetY);
		putInt("scale", role.assetScalePct);
		putInt("assetpx", role.assetPx);
		putInt("scaleunit", role.scaleUnit);
		putInt("gap", role.gapPx);
		putInt("animfront", role.animInFront ? 1 : 0);
			putInt("shapepx", role.shapePx);
		putInt("use", role.assetUse);
		putInt("arrowasset", role.useAssetAsArrow ? 1 : 0);
		putInt("conf", role.configured ? 1 : 0);
	}

	HANDLE file = CreateFileW(RolesPath().c_str(), GENERIC_WRITE, 0, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	DWORD written = 0;
	WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr);
	CloseHandle(file);
}

void LoadRoles()
{
	for (int i = 0; i < kMaxRoles; i++) g_roles[i] = RoleState();

	HANDLE file = CreateFileW(RolesPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	std::string raw;
	char buffer[8192];
	DWORD read = 0;
	while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read > 0)
		raw.append(buffer, buffer + read);
	CloseHandle(file);
	if (raw.empty()) return;

	size_t pos = 0;
	while (pos < raw.size())
	{
		size_t end = raw.find_first_of("\r\n", pos);
		if (end == std::string::npos) end = raw.size();
		std::string line = raw.substr(pos, end - pos);
		pos = end + 1;
		if (line.size() < 4 || line[0] != 'r') continue;
		size_t dot = line.find('.');
		size_t eq = line.find('=');
		if (dot == std::string::npos || eq == std::string::npos || dot > eq) continue;
		int index = 0;
		bool any = false;
		for (size_t i = 1; i < dot; i++)
		{
			char ch = line[i];
			if (ch < '0' || ch > '9') { any = false; break; }
			index = index * 10 + (ch - '0');
			any = true;
		}
		if (!any || index < 0 || index >= kMaxRoles) continue;
		std::string key = line.substr(dot + 1, eq - dot - 1);
		std::wstring value = WideFromUtf8(line.substr(eq + 1));

		RoleState& role = g_roles[index];
		if (key == "bg") role.backgroundPath = value;
		else if (key == "anim") role.animationPath = value;
		else if (key == "arrow") role.arrowPath = value;
		else
		{
			int number = _wtoi(value.c_str());
			if (key == "anchor") role.anchor = number;
			else if (key == "ox") role.offsetX = number;
			else if (key == "oy") role.offsetY = number;
			else if (key == "scale") role.assetScalePct = number;
			else if (key == "assetpx") role.assetPx = number;
			else if (key == "scaleunit") role.scaleUnit = number;
			else if (key == "gap") role.gapPx = number;
			else if (key == "animfront") role.animInFront = number != 0;
					else if (key == "shapepx") role.shapePx = number;
			else if (key == "use") role.assetUse = number;
			else if (key == "arrowasset") role.useAssetAsArrow = number != 0;
			else if (key == "conf") role.configured = number != 0;
		}
	}
}



// 打开 Windows 的「鼠标指针大小」（辅助功能）：调档交给系统，系统按 CursorBaseSize 重贴，
// 比程序里自己插值放大省得多，也不会糊。Win11 与 Win10 的 URI 不一样，逐个试，最后退回设置首页。
bool OpenSystemCursorSizeSettings()
{
	// shell32 在 core.h 里已链接；这里只用 ShellExecuteW，不需要额外初始化 CoInitialize
	const wchar_t* uris[] = {
		L"ms-settings:easeofaccess-mousepointer",              // Win11：辅助功能 → 鼠标指针与触控
		L"ms-settings:easeofaccess-cursorandpointersize",      // Win10：轻松使用 → 光标与指针大小
		L"ms-settings:easeofaccess",                           // 兜底：辅助功能首页
	};
	for (const wchar_t* uri : uris)
	{
		HINSTANCE r = ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
		if ((INT_PTR)r > 32) return true;
	}
	HINSTANCE r = ShellExecuteW(nullptr, L"open", L"control.exe", L"main.cpl", nullptr, SW_SHOWNORMAL);
	return (INT_PTR)r > 32;
}

// 系统当前的指针像素尺寸。文档（about-cursors.md §Cursor Sizes）明确：
// 用户改「鼠标指针大小」只反映在 SM_CXCURSOR 上，且必须问 DPI 感知版 GetSystemMetricsForDpi，
// 否则不分 DPI 的程序永远读到虚拟化的 32。
int SystemCursorSizePx()
{
	int dpi = GetDpiForSystem();
	if (dpi <= 0) dpi = 96;
	int v = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
	if (v < 16) v = 32;
	return v;
}

// ---------------------------------------------------------------- 开机自动应用
// 为什么需要它：登录时 Windows 按方案 + CursorBaseSize 重新贴一遍光标（默认 32px），
// 我们装进会话的 256px 当场被换掉，桌面箭头就变回「小」。SetSystemCursor 只活一个会话，
// 所以只能靠启动项在登录后再装一次——这不是兜底，是唯一可行的时机。
const wchar_t* const kStartupArgument = L"--apply-silent";
static const wchar_t* kStartupShortcutName = L"Custom Cursor.lnk";
// 任务管理器「启动」页关掉某一项，就在这里留 12 字节：首字节 03/01 = 禁用，02/00 = 启用
static const wchar_t* kStartupApprovedKey =
	L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

static std::wstring HexWord(long value)
{
	wchar_t buffer[16] = {};
	swprintf_s(buffer, L"%08X", (unsigned)value);
	return buffer;
}

std::wstring CurrentExePath()
{
	wchar_t path[MAX_PATH * 2] = {};
	DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
	if (length == 0 || length >= MAX_PATH * 2) return std::wstring();
	return path;
}

std::wstring StartupShortcutPath()
{
	PWSTR folder = nullptr;
	if (FAILED(SHGetKnownFolderPath(FOLDERID_Startup, KF_FLAG_DEFAULT, nullptr, &folder)) || !folder)
		return std::wstring();
	std::wstring path = std::wstring(folder) + L"\\" + kStartupShortcutName;
	CoTaskMemFree(folder);
	return path;
}

bool StartupEntryExists()
{
	std::wstring link = StartupShortcutPath();
	if (link.empty()) return false;
	return GetFileAttributesW(link.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool StartupEntryDisabled()
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupApprovedKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
		return false;
	BYTE data[64] = {};
	DWORD type = 0, size = sizeof(data);
	bool disabled = false;
	if (RegQueryValueExW(key, kStartupShortcutName, nullptr, &type, data, &size) == ERROR_SUCCESS &&
		type == REG_BINARY && size >= 1)
		disabled = (data[0] & 1) != 0;
	RegCloseKey(key);
	return disabled;
}

static void EnableStartupEntry()
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupApprovedKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
		return;
	// 12 字节：首字节 02 = 启用，后 11 字节是「禁用时间」的 FILETIME，置 0 等于没被禁用过
	BYTE data[12] = { 0x02 };
	RegSetValueExW(key, kStartupShortcutName, 0, REG_BINARY, data, sizeof(data));
	RegCloseKey(key);
}

// target / args 传 nullptr 表示那一项不关心
static bool LoadShortcut(const std::wstring& linkPath, std::wstring* target, std::wstring* args)
{
	IShellLinkW* link = nullptr;
	if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link)) || !link)
		return false;

	bool ok = false;
	IPersistFile* file = nullptr;
	if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&file)) && file)
	{
		if (SUCCEEDED(file->Load(linkPath.c_str(), STGM_READ)))
		{
			if (target)
			{
				wchar_t buffer[MAX_PATH * 2] = {};
				if (SUCCEEDED(link->GetPath(buffer, MAX_PATH * 2, nullptr, SLGP_RAWPATH)))
					*target = buffer;
			}
			if (args)
			{
				wchar_t buffer[512] = {};
				if (SUCCEEDED(link->GetArguments(buffer, 512)))
					*args = buffer;
			}
			ok = true;
		}
		file->Release();
	}
	link->Release();
	return ok;
}

bool ReadStartupEntry(std::wstring& target, std::wstring& args)
{
	std::wstring link = StartupShortcutPath();
	if (link.empty()) return false;
	return LoadShortcut(link, &target, &args);
}

bool EnsureStartupEntry(std::wstring& error)
{
	error.clear();
	std::wstring link = StartupShortcutPath();
	if (link.empty())
	{
		error = L"取不到「启动」文件夹路径";
		return false;
	}
	std::wstring exe = CurrentExePath();
	if (exe.empty())
	{
		error = L"取不到自身 exe 路径";
		return false;
	}

	// 差量：目标和参数都对就不重写。重写会刷新文件时间戳，让系统把这一项当「新装的启动项」重排。
	std::wstring target, args;
	bool same = LoadShortcut(link, &target, &args) &&
		_wcsicmp(target.c_str(), exe.c_str()) == 0 && args == kStartupArgument;

	if (!same)
	{
		IShellLinkW* shell = nullptr;
		HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&shell);
		if (FAILED(hr) || !shell)
		{
			error = L"创建快捷方式对象失败（0x" + HexWord(hr) + L"）";
			return false;
		}
		shell->SetPath(exe.c_str());
		shell->SetArguments(kStartupArgument);
		size_t slash = exe.find_last_of(L'\\');
		if (slash != std::wstring::npos) shell->SetWorkingDirectory(exe.substr(0, slash).c_str());
		shell->SetIconLocation(exe.c_str(), 0);
		shell->SetDescription(L"Custom Cursor：登录后按当前方案重新应用系统光标");

		IPersistFile* file = nullptr;
		hr = shell->QueryInterface(IID_IPersistFile, (void**)&file);
		if (SUCCEEDED(hr) && file)
		{
			hr = file->Save(link.c_str(), TRUE);
			file->Release();
		}
		shell->Release();
		if (FAILED(hr))
		{
			error = L"写快捷方式失败（0x" + HexWord(hr) + L"）";
			return false;
		}
	}

	// 文件在、但其实被任务管理器关掉了：这种「看起来对」最坑，顺手改回启用
	if (StartupEntryDisabled()) EnableStartupEntry();
	return true;
}

bool RemoveStartupEntry(std::wstring& error)
{
	error.clear();
	std::wstring link = StartupShortcutPath();
	if (link.empty())
	{
		error = L"取不到「启动」文件夹路径";
		return false;
	}

	bool ok = true;
	if (GetFileAttributesW(link.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(link.c_str()))
	{
		error = L"删除快捷方式失败（错误码 " + std::to_wstring(GetLastError()) + L"）";
		ok = false;
	}

	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupApprovedKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS)
	{
		RegDeleteValueW(key, kStartupShortcutName);
		RegCloseKey(key);
	}
	return ok;
}

void SyncStartupEntry()
{
	// 配置说「已应用」就该有启动项（含 exe 被挪位置后改指当前路径）；说没有就剪掉。
	// 启动项和配置不一致的最后一道保证：静默启动时还有一次同样的判断。
	std::wstring error;
	if (g.startupApplied) EnsureStartupEntry(error);
	else if (StartupEntryExists()) RemoveStartupEntry(error);
}

bool HasStartupArgument()
{
	int count = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &count);
	if (!argv) return false;
	bool found = false;
	for (int i = 1; i < count; i++)
	{
		if (_wcsicmp(argv[i], kStartupArgument) == 0)
		{
			found = true;
			break;
		}
	}
	LocalFree(argv);
	return found;
}
