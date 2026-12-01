// p7_app.cpp - 入口、窗口过程、DPI、消息循环。
// 启动序列与窗口风格严格对齐 E:\GitHub\C\Excel\src\p8b_app.cpp 的 wWinMain：
// 无 WS_THICKFRAME、无 WM_NCCALCSIZE 改写、创建后不再二次 SetWindowPos。
#include "core.h"
#include "resource.h"
#include "ui_layout.h"
#include "ui_commands.h"
#include "ui_paint.h"
#include "ui_input.h"

AppState g = {};

static const wchar_t* kMainClass = L"CustomCursorMain";

static RECT CenteredRect(int width, int height)
{
	RECT work = {};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	int x = work.left + ((work.right - work.left) - width) / 2;
	int y = work.top + ((work.bottom - work.top) - height) / 2;
	RECT out = { x, y, x + width, y + height };
	return out;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_CREATE:
		g.hwnd = hwnd;
		InitApplyProgress();   // 挂上「正在应用 N/17」的进度回调，应用期间窗口才有反馈
		InitPaintHooks();      // 挂上「系统光标换过 → 行图标缓存作废」
		return 0;

	case WM_ERASEBKGND:
		return 1;

	case WM_NCACTIVATE:
		return TRUE;

	case WM_PAINT:
		OnPaint(hwnd);
		return 0;

	case WM_SIZE:
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;

	case WM_GETMINMAXINFO:
	{
		MINMAXINFO* info = (MINMAXINFO*)lParam;
		info->ptMinTrackSize.x = S(900);
		info->ptMinTrackSize.y = S(740);
		MONITORINFO monitor = { sizeof(monitor) };
		if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
		{
			info->ptMaxPosition.x = monitor.rcWork.left - monitor.rcMonitor.left;
			info->ptMaxPosition.y = monitor.rcWork.top - monitor.rcMonitor.top;
			info->ptMaxSize.x = monitor.rcWork.right - monitor.rcWork.left;
			info->ptMaxSize.y = monitor.rcWork.bottom - monitor.rcWork.top;
		}
		return 0;
	}

	case WM_DPICHANGED:
	{
		int dpi = (int)LOWORD(wParam);
		OnDpiChanged(hwnd, dpi);
		RECT* suggested = (RECT*)lParam;
		if (suggested)
			SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
				suggested->right - suggested->left, suggested->bottom - suggested->top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		return 0;
	}

	case WM_MOUSEMOVE:
		OnMouseMove({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		return 0;

	case WM_LBUTTONDOWN:
		SetFocus(hwnd);
		OnLButtonDown({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		return 0;

	case WM_LBUTTONUP:
		OnLButtonUp({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		return 0;

	case WM_LBUTTONDBLCLK:
		OnLButtonDblClk({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		return 0;

	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
		if (OnKeyDown(wParam, lParam)) return 0;
		break;

	case WM_CHAR:
		if (g.editField)
		{
			OnChar((wchar_t)wParam);
			return 0;
		}
		break;

	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT)
		{
			SetCursor(CurrentUiCursor());
			return TRUE;
		}
		break;

	case WM_TIMER:
		if (wParam == kTimerAsset)
		{
			OnAnimTick();
			return 0;
		}
		if (wParam == kTimerCaret)
		{
			// 插入符闪烁：看不见光标就无法判断自己点进了哪个数字框
			g.caretOn = !g.caretOn;
			InvalidateRect(hwnd, nullptr, FALSE);
			return 0;
		}
		break;

	case WM_MOUSEWHEEL:
	{
		POINT p = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
		ScreenToClient(hwnd, &p);
		OnMouseWheel(p, (int)GET_WHEEL_DELTA_WPARAM(wParam));
		return 0;
	}

	case WM_DROPFILES:
	{
		HDROP drop = (HDROP)wParam;
		wchar_t path[MAX_PATH * 2] = {};
		if (DragQueryFileW(drop, 0, path, MAX_PATH * 2) > 0)
		{
			CommitEdit();   // 数值框正编辑着时拖进来，先把编辑收掉
			HandleDroppedFile(path);
		}
		else SetStatus(L"拖入的内容不是文件", true);
		DragFinish(drop);
		return 0;
	}

	case WM_CLOSE:
		SaveConfig();
		DestroyWindow(hwnd);
		return 0;

	case WM_DESTROY:
		StopAssetTimer();
		StopCaretBlink();
		RevokeDropTarget();
		SaveConfig();
		SaveRoles();
		// 资源在哪定义就在哪释放，由壳层按顺序点名：绘制缓存 → 界面光标 → 字体
		ReleasePaintResources();
		ReleaseCommandResources();
		ReleaseFonts();
		g.hwnd = nullptr;
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hwnd, message, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show)
{
	typedef BOOL(WINAPI* SetDpiAwarenessContextFn)(DPI_AWARENESS_CONTEXT);
	if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
	{
		auto setDpi = (SetDpiAwarenessContextFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
		if (setDpi) setDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	}

	HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES };
	InitCommonControlsEx(&controls);

	EnsureAppDirectories();
	LoadConfig();
	LoadRoles();

	// 开机静默应用：只装光标，不注册窗口类、不建窗口、不启动动画时钟，装完就退。
	// 由 shell:startup 里的 Custom Cursor.lnk 带 --apply-silent 触发（见 EnsureStartupEntry）。
	if (HasStartupArgument())
	{
		int code = 0;
		if (g.startupApplied)
		{
			std::wstring error;
			int applied = 0, live = 0;
			if (!ApplyAllConfigured(error, applied, live)) code = 1;   // 失败也留着启动项，下次登录重试
		}
		else
		{
			// 配置里已经不是「已应用」了，启动项却还在：自己剪掉，不让它白跑一辈子
			std::wstring error;
			RemoveStartupEntry(error);
		}
		if (comResult == S_OK || comResult == S_FALSE) CoUninitialize();
		return code;
	}

	HealStaleCursors();   // 配置里什么都没有、系统上却还挂着我们的图（比如数据目录被删了）：这里恢复
	SyncStartupEntry();   // 启动项与 startup= 对齐（exe 被挪过位置就在这一步改指当前路径）

	g.dpi = GetDpiForSystem();
	if (g.dpi <= 0) g.dpi = 96;
	g.scale = MulDiv(g.dpi, 100, 96);
	ApplyTheme();
	ApplyFonts();

	HICON iconLarge = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
		GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
	HICON iconSmall = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
		GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);

	WNDCLASSEXW mainClass = { sizeof(mainClass) };
	mainClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS | CS_DROPSHADOW;
	mainClass.lpfnWndProc = WndProc;
	mainClass.hInstance = instance;
	mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	mainClass.hIcon = iconLarge ? iconLarge : LoadIconW(nullptr, IDI_APPLICATION);
	mainClass.hIconSm = iconSmall ? iconSmall : LoadIconW(nullptr, IDI_APPLICATION);
	mainClass.hbrBackground = nullptr;
	mainClass.lpszClassName = kMainClass;
	if (!RegisterClassExW(&mainClass)) return 0;
	g.instance = instance;

	RECT placement = CenteredRect(S(1180), S(760));
	HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, kMainClass, L"Custom Cursor",
		WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
		placement.left, placement.top,
		placement.right - placement.left, placement.bottom - placement.top,
		nullptr, nullptr, instance, nullptr);
	if (!hwnd) return 0;

	int windowDpi = GetDpiForWindow(hwnd);
	if (windowDpi > 0 && windowDpi != g.dpi)
	{
		g.dpi = windowDpi;
		g.scale = MulDiv(g.dpi, 100, 96);
		ApplyFonts();
	}
	if (iconLarge) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)iconLarge);
	if (iconSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)iconSmall);

	Recompose();
	SetUiCursorFile(RoleCachePath(g.roleIndex));   // 上次已经装过的类型，打开就显示它的真身
	if (!RegisterDropTarget(hwnd)) DragAcceptFiles(hwnd, TRUE);   // OLE 注册失败时退化为 WM_DROPFILES

	ShowWindow(hwnd, show ? show : SW_SHOW);
	UpdateWindow(hwnd);

	MSG message = {};
	while (GetMessageW(&message, nullptr, 0, 0) > 0)
	{
		TranslateMessage(&message);
		DispatchMessageW(&message);
	}

	if (comResult == S_OK || comResult == S_FALSE) CoUninitialize();
	return 0;
}

