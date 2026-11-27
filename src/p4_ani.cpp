// p4_ani.cpp - .ani（RIFF/ACON）生成、注册表接管、备份与恢复。
#include "core.h"
#include <stdlib.h>

static const wchar_t* kCursorsKey = L"Control Panel\\Cursors";

// SDK 里 OCR_HELP / OCR_PIN 的可见性跟 WINVER 版本段有关，缺了就按 WinUser.h 的原始数值补上
#ifndef OCR_HELP
#define OCR_HELP 32651
#endif
#ifndef OCR_PIN
#define OCR_PIN 32671
#endif
#ifndef IDC_PIN
#define IDC_PIN 32671
#endif

// ---------------------------------------------------------------- 字节写入
static void PutU16(std::vector<uint8_t>& out, uint16_t value)
{
	out.push_back((uint8_t)(value & 0xFF));
	out.push_back((uint8_t)((value >> 8) & 0xFF));
}

static void PutU32(std::vector<uint8_t>& out, uint32_t value)
{
	out.push_back((uint8_t)(value & 0xFF));
	out.push_back((uint8_t)((value >> 8) & 0xFF));
	out.push_back((uint8_t)((value >> 16) & 0xFF));
	out.push_back((uint8_t)((value >> 24) & 0xFF));
}

static void PutChunk(std::vector<uint8_t>& out, const char* fourcc, const std::vector<uint8_t>& data)
{
	out.insert(out.end(), fourcc, fourcc + 4);
	PutU32(out, (uint32_t)data.size());
	out.insert(out.end(), data.begin(), data.end());
}

// ---------------------------------------------------------------- ICO 帧
// 32bpp BMP-in-ICO。type 必须是 2（cursor）：写 1（icon）系统会把它当图标处理，
// 热点被丢弃并强制居中（实测 LoadCursorFromFileW 返回 fIcon=1、hotspot=中心）。
// 热点按 .cur 约定写在 ICONDIRENTRY 的 wPlanes/wBitCount。
static std::vector<uint8_t> BuildIcoFrame(const CanvasFrame& frame, int width, int height,
	int hotspotX, int hotspotY, uint16_t icoType)
{
	int maskStride = ((width + 31) / 32) * 4;
	uint32_t xorSize = (uint32_t)width * height * 4;
	uint32_t andSize = (uint32_t)maskStride * height;
	uint32_t imageSize = 40 + xorSize + andSize;

	std::vector<uint8_t> out;
	PutU16(out, 0);              // reserved
	PutU16(out, icoType);        // 2 = cursor
	PutU16(out, 1);              // count
	out.push_back((uint8_t)(width >= 256 ? 0 : width));
	out.push_back((uint8_t)(height >= 256 ? 0 : height));
	out.push_back(0);            // color count
	out.push_back(0);            // reserved
	PutU16(out, (uint16_t)hotspotX);
	PutU16(out, (uint16_t)hotspotY);
	PutU32(out, imageSize);
	PutU32(out, 22);             // 6 + 16

	PutU32(out, 40);             // BITMAPINFOHEADER
	PutU32(out, (uint32_t)width);
	PutU32(out, (uint32_t)(height * 2));
	PutU16(out, 1);              // planes
	PutU16(out, 32);             // bit count
	PutU32(out, 0);              // compression = BI_RGB
	PutU32(out, xorSize + andSize);   // biSizeImage 含 AND 掩膜（与系统自带 .cur/.ani 一致）
	PutU32(out, 0); PutU32(out, 0); PutU32(out, 0); PutU32(out, 0);

	// 像素自下而上，转回非预乘 alpha
	for (int y = height - 1; y >= 0; y--)
	{
		const uint8_t* row = frame.bgra.data() + (size_t)y * width * 4;
		for (int x = 0; x < width; x++)
		{
			uint8_t a = row[x * 4 + 3];
			uint8_t b = 0, g = 0, r = 0;
			if (a)
			{
				uint32_t bb = (uint32_t)row[x * 4 + 0] * 255 / a;
				uint32_t gg = (uint32_t)row[x * 4 + 1] * 255 / a;
				uint32_t rr = (uint32_t)row[x * 4 + 2] * 255 / a;
				b = (uint8_t)(bb > 255 ? 255 : bb);
				g = (uint8_t)(gg > 255 ? 255 : gg);
				r = (uint8_t)(rr > 255 ? 255 : rr);
			}
			out.push_back(b); out.push_back(g); out.push_back(r); out.push_back(a);
		}
	}
	out.resize(out.size() + andSize, 0);
	return out;
}

// Jiffy = 1/60 秒，是 ANI 能表达的最小时间单位（16.67ms）。
// 逐帧时长按「累计取整」分配：先把整条时间轴换算成 jiffy 再取相邻差，
// 误差最多半帧且不会逐帧累积——每帧独立四舍五入的话，60fps 的素材播一圈就会慢/快几十毫秒。
static std::vector<uint32_t> JiffySchedule(const std::vector<int>& delaysMs)
{
	std::vector<uint32_t> out;
	out.reserve(delaysMs.size());
	double cumMs = 0.0;
	long long written = 0;   // 已经写出去的总 jiffy（按实际写入值累计，欠账不会留到后帧）
	for (int delay : delaysMs)
	{
		if (delay < 1) delay = 1;
		cumMs += delay;
		long long target = (long long)(cumMs * 60.0 / 1000.0 + 0.5);
		long long jiffy = target - written;
		if (jiffy < 1) jiffy = 1;
		if (jiffy > 60) jiffy = 60;   // 单帧最长 1 秒
		written += jiffy;
		out.push_back((uint32_t)jiffy);
	}
	if (out.empty()) out.push_back(1);
	return out;
}

static bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& bytes, std::wstring& error)
{
	EnsureAppDirectories();
	HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (handle == INVALID_HANDLE_VALUE)
	{
		error = L"无法写入 " + path;
		return false;
	}
	DWORD written = 0;
	BOOL ok = WriteFile(handle, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
	CloseHandle(handle);
	if (!ok || written != bytes.size())
	{
		error = L"写入不完整：" + path;
		return false;
	}
	return true;
}

// 单帧光标直接写 .cur —— 比 1 帧 .ani 更贴近系统原生，也没有动画壳子。
bool WriteCurFile(const CanvasResult& canvas, const std::wstring& path, std::wstring& error)
{
	error.clear();
	if (!canvas.valid())
	{
		error = L"合成结果为空";
		return false;
	}
	std::vector<uint8_t> cur = BuildIcoFrame(canvas.frames[0], canvas.width, canvas.height,
		canvas.hotspotX, canvas.hotspotY, 2);
	return WriteBytes(path, cur, error);
}

bool WriteAniFile(const CanvasResult& canvas, const std::wstring& path, std::wstring& error)
{
	error.clear();
	if (!canvas.valid())
	{
		error = L"合成结果为空";
		return false;
	}

	int frameCount = (int)canvas.frames.size();
	if (frameCount > 120) frameCount = 120;

	// 逐帧时长写 'rate' chunk（每个 uint32 = 该帧的 jiffy）。
	// 早先以为「带 rate 的 ANI 会被 LoadCursorFromFileW 拒收」，实测是错的：那次失败是帧头的
	// biPlanes/biBitCount 按 32 位写坏了（整个 BITMAPINFOHEADER 偏 4 字节），与 rate 无关。
	// tools\aniprobe.exe 用四个变体验过：rate 在 LIST 前/后、均匀/混合、大值，Windows 全部接受。
	// anih.JifRate 同时写「平均帧长」，万一某个系统只认它，总时长依旧对。
	std::vector<int> delaysMs;
	delaysMs.reserve((size_t)frameCount);
	for (int i = 0; i < frameCount; i++) delaysMs.push_back(canvas.frames[i].delayMs);
	std::vector<uint32_t> jiffies = JiffySchedule(delaysMs);

	long long totalJiffy = 0;
	for (uint32_t j : jiffies) totalJiffy += j;
	uint32_t jifRate = (uint32_t)((totalJiffy + frameCount / 2) / frameCount);
	if (jifRate < 1) jifRate = 1;

	std::vector<uint8_t> anih;
	PutU32(anih, 36);                     // cbSize
	PutU32(anih, (uint32_t)frameCount);   // cFrames
	PutU32(anih, (uint32_t)frameCount);   // cSteps
	PutU32(anih, (uint32_t)canvas.width); // cx
	PutU32(anih, (uint32_t)canvas.height);// cy
	PutU32(anih, 32);                     // cBitCount
	PutU32(anih, 1);                      // cPlanes
	PutU32(anih, jifRate);                // JifRate（平均；rate chunk 在场时按 rate 走）
	PutU32(anih, 1);                      // AF_ICON

	std::vector<uint8_t> rate;
	for (uint32_t j : jiffies) PutU32(rate, j);

	std::vector<uint8_t> framList;
	framList.insert(framList.end(), (const uint8_t*)"fram", (const uint8_t*)"fram" + 4);
	for (int i = 0; i < frameCount; i++)
	{
		std::vector<uint8_t> ico = BuildIcoFrame(canvas.frames[i], canvas.width, canvas.height,
			canvas.hotspotX, canvas.hotspotY, 2);
		PutChunk(framList, "icon", ico);
	}

	std::vector<uint8_t> body;
	PutChunk(body, "anih", anih);
	if (frameCount > 1) PutChunk(body, "rate", rate);   // 单帧没时长可言，不写
	PutChunk(body, "LIST", framList);

	std::vector<uint8_t> file;
	file.insert(file.end(), (const uint8_t*)"RIFF", (const uint8_t*)"RIFF" + 4);
	PutU32(file, (uint32_t)(body.size() + 4));
	file.insert(file.end(), (const uint8_t*)"ACON", (const uint8_t*)"ACON" + 4);
	file.insert(file.end(), body.begin(), body.end());

	if (!WriteBytes(path, file, error)) return false;

	// 写完自检：系统真收得下才算成功。万一某个 Windows 版本拒收 rate，退回「只有 JifRate」的版本，
	// 至少总时长还是对的（各帧等长），不会留下一个打不开的光标文件。
	HICON probe = (HICON)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
	if (probe) { DestroyIcon(probe); return true; }
	if (frameCount <= 1) return true;

	std::vector<uint8_t> body2;
	PutChunk(body2, "anih", anih);
	PutChunk(body2, "LIST", framList);
	std::vector<uint8_t> file2;
	file2.insert(file2.end(), (const uint8_t*)"RIFF", (const uint8_t*)"RIFF" + 4);
	PutU32(file2, (uint32_t)(body2.size() + 4));
	file2.insert(file2.end(), (const uint8_t*)"ACON", (const uint8_t*)"ACON" + 4);
	file2.insert(file2.end(), body2.begin(), body2.end());
	std::wstring ignored;
	WriteBytes(path, file2, ignored);
	return true;
}

// ---------------------------------------------------------------- 注册表
// 角色名 → 系统光标槽位。注册表写值只负责「重启后还在」，要让鼠标立刻换掉必须 SetSystemCursor。
struct CursorSlot
{
	const wchar_t* regName;
	UINT ocrId;
	LPCWSTR fallback;
};

static const CursorSlot kCursorSlots[] =
{
	{ L"Arrow",       OCR_NORMAL,      IDC_ARROW },
	{ L"IBeam",       OCR_IBEAM,       IDC_IBEAM },
	{ L"Wait",        OCR_WAIT,        IDC_WAIT },
	{ L"Crosshair",   OCR_CROSS,       IDC_CROSS },
	{ L"UpArrow",     OCR_UP,          IDC_UPARROW },
	{ L"SizeNWSE",    OCR_SIZENWSE,    IDC_SIZENWSE },
	{ L"SizeNESW",    OCR_SIZENESW,    IDC_SIZENESW },
	{ L"SizeWE",      OCR_SIZEWE,      IDC_SIZEWE },
	{ L"SizeNS",      OCR_SIZENS,      IDC_SIZENS },
	{ L"SizeAll",     OCR_SIZEALL,     IDC_SIZEALL },
	{ L"No",          OCR_NO,          IDC_NO },
	{ L"Hand",        OCR_HAND,        IDC_HAND },
	{ L"AppStarting", OCR_APPSTARTING, IDC_APPSTARTING },
	{ L"Help",        OCR_HELP,        IDC_HELP },
#ifdef OCR_PIN
	{ L"Pin",         OCR_PIN,         IDC_PIN },
#endif
};

static const CursorSlot* FindSlot(const wchar_t* regName)
{
	if (!regName) return nullptr;
	for (const CursorSlot& slot : kCursorSlots)
		if (!wcscmp(slot.regName, regName)) return &slot;
	return nullptr;
}

// 立刻替换活着的系统光标。SetSystemCursor 会自己销毁传入的句柄，所以句柄必须是自己 LoadImageW 的私有副本。
static bool SwapLiveCursor(const CursorSlot* slot, const std::wstring& path)
{
	if (!slot)
	{
		return false;
	}
	HICON icon = (HICON)LoadImageW(nullptr, path.c_str(), IMAGE_CURSOR, g.outW, g.outH,
		LR_LOADFROMFILE);
	if (!icon)
	{
		DWORD err = GetLastError();
		return false;
	}
	if (!SetSystemCursor(icon, slot->ocrId))
	{
		DWORD err = GetLastError();
		DestroyCursor(icon);
		return false;
	}
	return true;
}

// 恢复默认时同样要把活着的光标换回去：按恢复后的注册表值重新装，值缺失就退回系统标准光标
struct BackupEntry;

struct BackupEntry
{
	std::wstring name;
	bool existed = false;
	DWORD type = REG_SZ;
	std::wstring value;
};

static bool ReadValue(const std::wstring& name, BackupEntry& entry)
{
	entry.name = name;
	// "(Default)" 就是键的默认值：RegQueryValueEx 传 nullptr 才读得到，传字面量会读到一个不存在的值名
	const wchar_t* valueName = (name == L"(Default)") ? nullptr : name.c_str();
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
		return false;

	DWORD type = 0;
	DWORD size = 0;
	LONG status = RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &size);
	if (status != ERROR_SUCCESS || size == 0)
	{
		entry.existed = false;
		RegCloseKey(key);
		return true;
	}

	std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 2, 0);
	status = RegQueryValueExW(key, valueName, nullptr, &type, (LPBYTE)buffer.data(), &size);
	RegCloseKey(key);
	if (status != ERROR_SUCCESS) return false;

	entry.existed = true;
	if (type == REG_DWORD)
	{
		DWORD number = 0;
		entry.type = REG_DWORD;
		if (size >= sizeof(DWORD)) memcpy(&number, buffer.data(), sizeof(DWORD));
		else number = 0;
		entry.value = std::to_wstring(number);
		return true;
	}
	entry.type = type == REG_EXPAND_SZ ? REG_EXPAND_SZ : REG_SZ;
	entry.value = buffer.data();
	return true;
}

static bool WriteValue(const BackupEntry& entry)
{
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
		return false;
	const wchar_t* valueName = (entry.name == L"(Default)") ? nullptr : entry.name.c_str();

	LONG status;
	if (!entry.existed || entry.value.empty())
	{
		status = RegDeleteValueW(key, valueName);
		if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
	}
	else if (entry.type == REG_DWORD)
	{
		DWORD number = (DWORD)wcstoul(entry.value.c_str(), nullptr, 10);
		status = RegSetValueExW(key, valueName, 0, REG_DWORD, (const BYTE*)&number, sizeof(number));
	}
	else
	{
		status = RegSetValueExW(key, valueName, 0, entry.type,
			(const BYTE*)entry.value.c_str(), (DWORD)((entry.value.size() + 1) * sizeof(wchar_t)));
	}
	RegCloseKey(key);
	return status == ERROR_SUCCESS;
}

static bool SetCursorToFile(const std::wstring& regName, const std::wstring& path)
{
	BackupEntry entry;
	entry.name = regName;
	entry.existed = true;
	entry.type = REG_SZ;
	entry.value = path;
	return WriteValue(entry);
}

// 标记为「用户自定义方案」，否则重启/换主题后 Windows 会把这套值丢掉
static bool MarkCustomScheme()
{
	BackupEntry entry;
	entry.name = L"Scheme Source";
	entry.existed = true;
	entry.type = REG_DWORD;
	entry.value = L"1";
	return WriteValue(entry);
}

static std::wstring BackupFilePath() { return AppDataDirectory() + L"\\backup\\scheme.txt"; }

// 恢复默认时同样要把活着的光标换回去：按恢复后的注册表值重新装，值缺失就退回系统标准光标
static void RestoreLiveCursor(const CursorSlot& slot)
{
	BackupEntry entry;
	std::wstring path;
	if (ReadValue(slot.regName, entry) && entry.existed && !entry.value.empty())
	{
		wchar_t expanded[MAX_PATH * 2] = {};
		if (ExpandEnvironmentStringsW(entry.value.c_str(), expanded, MAX_PATH * 2))
			path = expanded;
		else
			path = entry.value;
	}
	if (!path.empty() && SwapLiveCursor(&slot, path)) return;

	// 关键：SetSystemCursor 会销毁传入的句柄，而 IDC_ARROW 这类系统光标是全局共享句柄，
	// 直接传进去会失败/把共享资源弄坏 —— 必须 CopyImage 出一份私有副本再传。
	HICON shared = (HICON)LoadImageW(nullptr, slot.fallback, IMAGE_CURSOR, 0, 0, LR_DEFAULTCOLOR);
	if (!shared) shared = LoadCursorW(nullptr, slot.fallback);
	if (!shared)
	{
		return;
	}
	HICON priv = (HICON)CopyImage(shared, IMAGE_CURSOR, 0, 0, 0);
	if (!priv)
	{
		return;
	}
	if (!SetSystemCursor(priv, slot.ocrId))
	{
		DestroyCursor(priv);
		return;
	}
}

bool HasBackup()
{
	return GetFileAttributesW(BackupFilePath().c_str()) != INVALID_FILE_ATTRIBUTES;
}

void CaptureBackupIfNeeded()
{
	if (HasBackup()) return;
	EnsureAppDirectories();

	std::wstring text;
	text += L"; Custom Cursor 原始光标方案备份\r\n";
	text += L"; 格式: 存在标记|类型|值名|值\r\n";

	BackupEntry items[22];
	int count = 0;
	for (int i = 0; i < kRoleCount; i++)
	{
		if (ReadValue(kRoles[i].regName, items[count])) count++;
	}
	ReadValue(L"(Default)", items[count]);
	count++;
	// Windows 靠 Scheme Source 判断这套值算「用户自定义方案」(1)；不改它，重启后会被方案默认值覆盖
	ReadValue(L"Scheme Source", items[count]);
	count++;

	std::wstring originalsDir = AppDataDirectory() + L"\\backup\\originals\\";
	EnsureAppDirectories();

	for (int i = 0; i < count; i++)
	{
		BackupEntry& entry = items[i];
		text += (entry.existed ? L"1" : L"0");
		text += L"|" + std::to_wstring((int)entry.type) + L"|" + entry.name + L"|" + entry.value + L"\r\n";

		if (!entry.existed || entry.value.empty()) continue;
		wchar_t expanded[MAX_PATH * 2] = {};
		if (!ExpandEnvironmentStringsW(entry.value.c_str(), expanded, MAX_PATH * 2)) continue;
		if (GetFileAttributesW(expanded) == INVALID_FILE_ATTRIBUTES) continue;
		size_t slash = entry.value.find_last_of(L"\\/");
		std::wstring fileName = (slash == std::wstring::npos) ? entry.name : entry.value.substr(slash + 1);
		std::wstring target = originalsDir + entry.name + L"_" + fileName;
		if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES)
			CopyFileW(expanded, target.c_str(), FALSE);
	}

	HANDLE handle = CreateFileW(BackupFilePath().c_str(), GENERIC_WRITE, 0, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return;
	int wideSize = (int)text.size();
	int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), wideSize, nullptr, 0, nullptr, nullptr);
	std::string utf8((size_t)bytes, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.c_str(), wideSize, utf8.data(), bytes, nullptr, nullptr);
	DWORD written = 0;
	WriteFile(handle, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
	CloseHandle(handle);
}

bool RestoreBackup(std::wstring& error)
{
	error.clear();
	if (!HasBackup())
	{
		// 没有备份（比如把 CustomCursorData 整个删掉了）也要能恢复：把指向本程序的注册表值清掉，
		// 再把活光标一个个换回系统标准光标，否则桌面上那张图会一直留着
		return RestoreAllToSystemDefaults(error);
	}

	HANDLE handle = CreateFileW(BackupFilePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (handle == INVALID_HANDLE_VALUE)
	{
		error = L"备份文件无法读取";
		return false;
	}
	std::string raw;
	char buffer[8192];
	DWORD read = 0;
	while (ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) && read > 0)
		raw.append(buffer, buffer + read);
	CloseHandle(handle);

	size_t pos = 0;
	int restored = 0;
	while (pos < raw.size())
	{
		size_t end = raw.find_first_of("\r\n", pos);
		if (end == std::string::npos) end = raw.size();
		std::string line = raw.substr(pos, end - pos);
		pos = end + 1;
		if (line.size() < 8 || line[0] == ';') continue;
		size_t p1 = line.find('|');
		size_t p2 = line.find('|', p1 + 1);
		size_t p3 = line.find('|', p2 + 1);
		if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos) continue;

		BackupEntry entry;
		entry.existed = line.compare(0, p1, "1") == 0;
		entry.type = (DWORD)atoi(line.substr(p1 + 1, p2 - p1 - 1).c_str());
		std::string nameUtf8 = line.substr(p2 + 1, p3 - p2 - 1);
		std::string valueUtf8 = line.substr(p3 + 1);

		int nameBytes = MultiByteToWideChar(CP_UTF8, 0, nameUtf8.c_str(), (int)nameUtf8.size(), nullptr, 0);
		entry.name.assign((size_t)nameBytes, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, nameUtf8.c_str(), (int)nameUtf8.size(), entry.name.data(), nameBytes);

		int valueBytes = MultiByteToWideChar(CP_UTF8, 0, valueUtf8.c_str(), (int)valueUtf8.size(), nullptr, 0);
		entry.value.assign((size_t)valueBytes, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, valueUtf8.c_str(), (int)valueUtf8.size(), entry.value.data(), valueBytes);

		if (entry.type != REG_EXPAND_SZ && entry.type != REG_DWORD) entry.type = REG_SZ;
		if (WriteValue(entry)) restored++;
	}

	if (restored == 0)
	{
		error = L"备份内容为空或不可解析";
		return false;
	}
	// 光写注册表不会让鼠标变回来：一个一个把活着的系统光标按恢复后的值重装
	for (const CursorSlot& slot : kCursorSlots) RestoreLiveCursor(slot);
	SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
	return true;
}

static void ReswapConfigured();
static void PruneCacheForRole(const std::wstring& regName, const std::wstring& keepPath);

// 单个类型恢复成「应用之前」的系统光标：清完素材之后必须做这一步，
// 否则注册表还指着我们写的那张 .ani，桌面上那张图会一直留着（看起来就是「清不掉」）。
bool RestoreRoleCursor(int roleIndex, std::wstring& error)
{
	error.clear();
	if (roleIndex < 0 || roleIndex >= kRoleCount)
	{
		error = L"类型越界";
		return false;
	}
	const wchar_t* regName = kRoles[roleIndex].regName;

	// 备份文件里按值名找原始值；找不到就当作「原本没有」，直接把值删掉
	BackupEntry target;
	target.name = regName;
	target.existed = false;
	if (HasBackup())
	{
		HANDLE handle = CreateFileW(BackupFilePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (handle != INVALID_HANDLE_VALUE)
		{
			std::string raw;
			char buffer[8192];
			DWORD read = 0;
			while (ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) && read > 0)
				raw.append(buffer, buffer + read);
			CloseHandle(handle);

			size_t pos = 0;
			while (pos < raw.size())
			{
				size_t end = raw.find_first_of("\r\n", pos);
				if (end == std::string::npos) end = raw.size();
				std::string line = raw.substr(pos, end - pos);
				pos = end + 1;
				if (line.size() < 8 || line[0] == ';') continue;
				size_t p1 = line.find('|');
				size_t p2 = line.find('|', p1 + 1);
				size_t p3 = line.find('|', p2 + 1);
				if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos) continue;

				std::string nameUtf8 = line.substr(p2 + 1, p3 - p2 - 1);
				int nameBytes = MultiByteToWideChar(CP_UTF8, 0, nameUtf8.c_str(), (int)nameUtf8.size(), nullptr, 0);
				std::wstring name((size_t)nameBytes, L'\0');
				MultiByteToWideChar(CP_UTF8, 0, nameUtf8.c_str(), (int)nameUtf8.size(), name.data(), nameBytes);
				if (name != regName) continue;

				target.existed = line.compare(0, p1, "1") == 0;
				target.type = (DWORD)atoi(line.substr(p1 + 1, p2 - p1 - 1).c_str());
				if (target.type != REG_EXPAND_SZ && target.type != REG_DWORD) target.type = REG_SZ;
				std::string valueUtf8 = line.substr(p3 + 1);
				int valueBytes = MultiByteToWideChar(CP_UTF8, 0, valueUtf8.c_str(), (int)valueUtf8.size(), nullptr, 0);
				target.value.assign((size_t)valueBytes, L'\0');
				MultiByteToWideChar(CP_UTF8, 0, valueUtf8.c_str(), (int)valueUtf8.size(), target.value.data(), valueBytes);
				break;
			}
		}
	}

	WriteValue(target);

	const CursorSlot* slot = FindSlot(regName);
	if (slot) RestoreLiveCursor(*slot);
	// 注册表已经不指向这些缓存了：一份都不留，免得再被谁按路径捡回去
	PruneCacheForRole(std::wstring(regName), std::wstring());
	// 广播后系统会按 32px 重贴其它已配置的类型，所以最后要把它们按当前画布再装一遍
	SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
	ReswapConfigured();
	return true;
}

// 内容指纹：同路径反复覆盖同名 .ani 时，系统可能一直沿用自己缓存的旧光标内容，// 于是「勾锁定 / 调档 / 换素材」看起来完全没反应。给文件名带上内容指纹，每次都是一个全新的文件。
static unsigned __int64 CanvasStamp(const CanvasResult& canvas)
{
	unsigned __int64 h = 1469598103934665603ULL;
	const uint8_t* head = (const uint8_t*)&canvas.width;
	for (size_t i = 0; i < sizeof(int) * 4; i++) { h ^= head[i]; h *= 1099511628211ULL; }
	for (size_t i = 0; i < canvas.frames.size(); i++)
	{
		const CanvasFrame& f = canvas.frames[i];
		const uint8_t* d = (const uint8_t*)&f.delayMs;
		for (size_t k = 0; k < sizeof(int); k++) { h ^= d[k]; h *= 1099511628211ULL; }
		for (size_t k = 0; k < f.bgra.size(); k++) { h ^= f.bgra[k]; h *= 1099511628211ULL; }
	}
	return h;
}

// 每个类型只留一份磁盘文件：写入新文件后把同名旧文件（含无指纹的老文件）删掉，注册表永远指向唯一的当前文件。
static bool ValueIsOurs(const std::wstring& value)
{
	return value.find(L"CustomCursorData") != std::wstring::npos;
}

// 不管有没有备份，把「指向本程序的」注册表值全删掉，再把活光标一个个换回系统标准光标。
// 这是「删了数据目录、桌面还是猪头」的唯一解：活光标是会话级内存替换，不换它就一直留着。
bool RestoreAllToSystemDefaults(std::wstring& error)
{
	error.clear();
	int cleared = 0;
	for (const CursorSlot& slot : kCursorSlots)
	{
		BackupEntry entry;
		if (ReadValue(slot.regName, entry) && entry.existed && ValueIsOurs(entry.value))
		{
			BackupEntry del;
			del.name = slot.regName;
			del.existed = false;
			if (WriteValue(del)) cleared++;
		}
		RestoreLiveCursor(slot);
	}
	// 缓存文件已经没有注册表指向了，一份不留
	{
		std::wstring dir = AppDataDirectory() + L"\\cache\\";
		for (const wchar_t* pattern : { L"*.ani", L"*.cur" })
		{
			WIN32_FIND_DATAW data = {};
			HANDLE find = FindFirstFileW((dir + pattern).c_str(), &data);
			if (find == INVALID_HANDLE_VALUE) continue;
			do { DeleteFileW((dir + data.cFileName).c_str()); } while (FindNextFileW(find, &data));
			FindClose(find);
		}
	}
	SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
	return true;
}

// 启动自愈：一个类型都没配置，就认为「用户不要任何自定义」——把系统光标整体恢复成标准光标。
// 必须无条件做：活光标是会话级内存替换，就算注册表被清空/数据目录被删，桌面上那张图也会一直留着。
void HealStaleCursors()
{
	for (int i = 0; i < kRoleCount; i++)
		if (g_roles[i].configured) return;
	std::wstring error;
	RestoreAllToSystemDefaults(error);
}

static void PruneCacheForRole(const std::wstring& regName, const std::wstring& keepPath)
{
	std::wstring dir = AppDataDirectory() + L"\\cache\\";
	std::wstring patterns[4] = { dir + regName + L"_*.ani", dir + regName + L"_*.cur",
		dir + regName + L".ani", dir + regName + L".cur" };
	for (int i = 0; i < 4; i++)
	{
		WIN32_FIND_DATAW data = {};
		HANDLE find = FindFirstFileW(patterns[i].c_str(), &data);
		if (find == INVALID_HANDLE_VALUE) continue;
		do
		{
			std::wstring full = dir + data.cFileName;
			if (_wcsicmp(full.c_str(), keepPath.c_str()) != 0) DeleteFileW(full.c_str());
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
}

// ---------------------------------------------------------------- 应用
static bool ApplyRole(int roleIndex, bool& liveOk, std::wstring& error)
{
	liveOk = false;
	CanvasResult canvas;
	if (!ComposeRoleForApply(roleIndex, canvas, error)) return false;

	const wchar_t* regName = kRoles[roleIndex].regName;
	bool animated = canvas.frames.size() > 1;
	wchar_t stamp[24] = {};
	swprintf_s(stamp, L"%016llx", (unsigned long long)CanvasStamp(canvas));
	std::wstring path = AppDataDirectory() + L"\\cache\\" + regName + L"_" + std::wstring(stamp)
		+ (animated ? L".ani" : L".cur");
	bool wrote = animated ? WriteAniFile(canvas, path, error) : WriteCurFile(canvas, path, error);
	if (!wrote) return false;
	PruneCacheForRole(regName, path);

	// 注册表负责「重启后还在」，SetSystemCursor 负责「现在立刻换掉」。
	// 活光标换不掉不该拖累注册表，否则等于什么都没做。
	const CursorSlot* slot = FindSlot(regName);
	liveOk = SwapLiveCursor(slot, path);
	if (!SetCursorToFile(regName, path))
	{
		error = L"注册表写入失败：" + std::wstring(regName);
		return false;
	}
	return true;
}

int PointerBaseSize()
{
	int pixels = 0;
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
	{
		DWORD type = 0, size = sizeof(DWORD), value = 0;
		if (RegQueryValueExW(key, L"CursorBaseSize", nullptr, &type, (LPBYTE)&value, &size) == ERROR_SUCCESS &&
			type == REG_DWORD)
			pixels = (int)value;
		RegCloseKey(key);
	}
	if (pixels < 32 || pixels > 256) pixels = GetSystemMetrics(SM_CXCURSOR);
	if (pixels < 32) pixels = 32;
	if (pixels > 256) pixels = 256;
	return pixels;
}

bool SetPointerBaseSize(int pixels, std::wstring& error)
{
	error.clear();
	if (pixels < 32) pixels = 32;
	if (pixels > 256) pixels = 256;

	// 0x2029 是设置应用「鼠标指针大小」滑杆内部用的那条参数：pvParam 直接收像素值（32–256，不是 1–15 档）。
	// SPI_SETCURSORS / WM_SETTINGCHANGE 都不会当场重算尺寸——实测把 CursorBaseSize 写成 96 之后
	// SM_CXCURSOR 仍报 32、活光标仍是 32px，只有这条会真的重算，所以它是唯一能让「改尺寸」立即生效的入口。
	BOOL ok = SystemParametersInfoW(0x2029, 0, (PVOID)(INT_PTR)pixels, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);

	int actual = 0;
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
	{
		DWORD type = 0, size = sizeof(DWORD), value = 0;
		if (RegQueryValueExW(key, L"CursorBaseSize", nullptr, &type, (LPBYTE)&value, &size) == ERROR_SUCCESS &&
			type == REG_DWORD)
			actual = (int)value;
		RegCloseKey(key);
	}
	if (actual != pixels)
	{
		// 参数被系统拒了就走注册表兜底；这次要用户重启/重新登录才会生效，所以只当降级路径。
		HKEY write = nullptr;
		if (RegOpenKeyExW(HKEY_CURRENT_USER, kCursorsKey, 0, KEY_SET_VALUE, &write) == ERROR_SUCCESS)
		{
			DWORD value = (DWORD)pixels;
			RegSetValueExW(write, L"CursorBaseSize", 0, REG_DWORD, (const BYTE*)&value, sizeof(value));
			RegCloseKey(write);
		}
		error = L"系统没接受这个指针尺寸（0x2029 ret=" + std::to_wstring(ok) + L"），已写注册表，需重新登录才生效";
		return false;
	}
	return true;
}

std::wstring RoleCachePath(int roleIndex)
{
	if (roleIndex < 0 || roleIndex >= kRoleCount) return std::wstring();
	std::wstring dir = AppDataDirectory() + L"\\cache\\";
	std::wstring regName = kRoles[roleIndex].regName;
	// 新文件名带内容指纹（RegName_<hash>.ani/.cur），旧的无指纹名也认，取时间最新的那个。
	std::wstring patterns[4] = { dir + regName + L"_*.ani", dir + regName + L"_*.cur",
		dir + regName + L".ani", dir + regName + L".cur" };
	std::wstring best;
	ULONGLONG bestTime = 0;
	for (int i = 0; i < 4; i++)
	{
		WIN32_FIND_DATAW data = {};
		HANDLE find = FindFirstFileW(patterns[i].c_str(), &data);
		if (find == INVALID_HANDLE_VALUE) continue;
		do
		{
			ULONGLONG t = ((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32) |
				data.ftLastWriteTime.dwLowDateTime;
			if (t >= bestTime)
			{
				bestTime = t;
				best = dir + data.cFileName;
			}
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
	return best;
}

// SPI_SETCURSORS 会按系统缓存里的 SM_CXCURSOR 重新贴一遍光标，把刚装好的 256px 又缩成 32px。
// 所以广播之后必须按画布尺寸再装一次，最后留在桌面上的才是我们要的像素数。
static void ReswapConfigured()
{
	for (int i = 0; i < kRoleCount; i++)
	{
		if (!g_roles[i].configured) continue;
		const CursorSlot* slot = FindSlot(kRoles[i].regName);
		if (!slot) continue;
		std::wstring path = RoleCachePath(i);
		if (path.empty()) continue;
		SwapLiveCursor(slot, path);
	}
}

bool ApplyCurrentRole(std::wstring& error)
{
	CaptureBackupIfNeeded();
	bool live = false;
	if (!ApplyRole(g.roleIndex, live, error)) return false;
	SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
	ReswapConfigured();
	return true;
}

// 进度回调：界面层启动时挂上（p4 直接依赖 UI 会让自检程序链接失败）
void (*g_applyProgress)(int done, int total, const wchar_t* label) = nullptr;

// 应用 17 个类型是同步的，一次 2–4 秒。期间不泵消息 = 窗口点 X 没反应、只能结束进程。
// 这里只处理排队消息，遇到 WM_CLOSE 就原样留着（不 Dispatch，避免在循环里销毁窗口），返回 false 让调用方收尾退出。
static bool PumpUiOrCancel()
{
	if (!g.hwnd) return true;
	MSG msg;
	while (PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE))
	{
		if (msg.message == WM_CLOSE || msg.message == WM_QUIT) return false;
		if (msg.message == WM_PAINT)
		{
			// 只把重绘吃掉，其余消息留给主循环，避免在应用过程中触发点击等副作用
			if (!PeekMessageW(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE)) break;
			UpdateWindow(g.hwnd);
			continue;
		}
		break;
	}
	return true;
}

bool ApplyAllConfigured(std::wstring& error, int& appliedCount, int& liveCount)
{
	error.clear();
	appliedCount = 0;
	liveCount = 0;
	CaptureBackupIfNeeded();

	bool cancelled = false;
	std::wstring firstError;
	int configured = 0;
	for (int i = 0; i < kRoleCount; i++)
	{
		if (!g_roles[i].configured) continue;
		configured++;
		if (!PumpUiOrCancel()) { cancelled = true; break; }
		// 进度回调交给界面层（p4 不能直接依赖 UI，否则自检程序链接不进来）
		if (g_applyProgress) g_applyProgress(appliedCount + 1, configured, kRoles[i].label);
		bool live = false;
		std::wstring one;
		if (!ApplyRole(i, live, one))
		{
			if (firstError.empty()) firstError = std::wstring(kRoles[i].label) + L"：" + one;
			continue;      // 一个类型失败不该把其余类型一起废掉
		}
		appliedCount++;
		if (live) liveCount++;
	}

	if (cancelled)
	{
		error = L"已中断";
		return appliedCount > 0;
	}


	if (appliedCount == 0)
	{
		error = firstError.empty() ? L"还没有任何已配置的类型" : firstError;
		return false;
	}
	MarkCustomScheme();
	// 只用 SPIF_SENDCHANGE：带上 SPIF_UPDATEINIFILE 会让系统把内存里的旧方案回写注册表，把刚写的值盖掉
	SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
	ReswapConfigured();          // 广播会按 32px 重贴，必须最后再按画布尺寸装一遍
	error = firstError;
	return true;
}

bool ApplyWholeSet(std::wstring& error, int& appliedCount, int& liveCount)
{
	error.clear();
	appliedCount = 0;
	liveCount = 0;

	RoleState tpl = g_roles[g.roleIndex];          // 模板：当前类型的动画与几何
	// 没有动画也照样做：这套的意义是「17 个槽位形态统一 1 档」，动画属于加分项，
	// 之前一拦下来就会留下「其他图标还是系统 aero 15 档大图」的口子。
	std::wstring arrowAsset = tpl.arrowPath;
	bool useArrow = tpl.useAssetAsArrow && !arrowAsset.empty();

		// 17 个类型全部重写：几何取默认（内置箭头 = 画布短边 0.375×0.625，素材尺寸/间距用模板当前的绝对值），
		// 清掉各自的背景（会盖住一切），只有「箭头」这一格沿用模板里的箭头素材（如果开了）。
	for (int i = 0; i < kRoleCount; i++)
	{
		RoleState role;
		role.configured = true;
		role.animationPath = tpl.animationPath;
		role.assetUse = 1;                          // 拖入的新素材默认进旁侧动画
		role.assetPx = tpl.assetPx;
		role.gapPx = tpl.gapPx;
		role.anchor = tpl.anchor;
		role.animInFront = tpl.animInFront;
		role.shapePx = 32;                          // 旧字段，不参与计算
		if (i == 0 && useArrow)
		{
			role.useAssetAsArrow = true;
			role.arrowPath = arrowAsset;
		}
		g_roles[i] = role;
	}

	SaveConfig();
	SaveRoles();
	return ApplyAllConfigured(error, appliedCount, liveCount);
}



