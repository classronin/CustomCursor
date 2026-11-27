// p2_image.cpp - 素材解码：GIF 走 giflib（含动态 GIF 合成），
// WebP 走 libwebp（WebPAnimDecoder，含混合与处置），其余静态格式走 WIC。
// 统一输出：预乘 BGRA，自上而下，单帧一 buffer。
#include "core.h"
#include <wincodec.h>
#include <gif_lib.h>
#include "webp/decode.h"
#include "webp/demux.h"

#pragma comment(lib, "windowscodecs.lib")

ImageAsset g_asset;
int g_assetFrame = 0;
int g_assetTimerMs = 0;
std::wstring g_lastAssetCopyPath;

static int ClampFrames(int count)
{
	if (count < 0) return 0;
	if (count > 600) return 600;   // 帧上限，避免恶意素材吃满内存
	return count;
}

// 浏览器口径的帧时长（Chromium 的 GIF 解码器就是这么定的）：GIF 里 delay 只有 0 或 1 厘秒
// （≤10ms）的帧，浏览器一律按 100ms 播；否则那些「0 延迟」的 GIF 会以 60fps 狂闪。
// WebP 的 ANMF 时长是毫秒，0 表示没写，同样退回 100ms（或上一帧的时长）。
// 统一在解码这一层归一，后面的合成、预览、.ani 全用同一个毫秒数——这样 GIF 和 WebP 才可能同速。
static int BrowserDelay(int rawMs, int fallbackMs)
{
	if (rawMs <= 0) return fallbackMs > 0 ? fallbackMs : 100;
	if (rawMs <= 10) return 100;
	return rawMs;
}

static std::wstring LowerExtension(const std::wstring& path)
{
	size_t dot = path.find_last_of(L'.');
	if (dot == std::wstring::npos) return L"";
	std::wstring ext = path.substr(dot + 1);
	for (wchar_t& ch : ext) ch = (wchar_t)towlower(ch);
	return ext;
}

// ---------------------------------------------------------------- WIC
static bool DecodeWithWIC(const std::wstring& path, ImageAsset& out, std::wstring& error)
{
	IWICImagingFactory* factory = nullptr;
	HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&factory));
	if (FAILED(hr) || !factory)
	{
		error = L"WIC 工厂创建失败";
		return false;
	}

	IWICBitmapDecoder* decoder = nullptr;
	hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
		WICDecodeMetadataCacheOnLoad, &decoder);
	if (FAILED(hr) || !decoder)
	{
		factory->Release();
		error = L"无法解码该文件（格式不支持或文件损坏）";
		return false;
	}

	UINT frameCount = 0;
	decoder->GetFrameCount(&frameCount);
	if (frameCount == 0) frameCount = 1;

	// 多尺寸图标取面积最大的一帧；其余格式只有一帧。
	UINT best = 0;
	UINT bestArea = 0;
	for (UINT i = 0; i < frameCount; i++)
	{
		IWICBitmapFrameDecode* frame = nullptr;
		if (FAILED(decoder->GetFrame(i, &frame)) || !frame) continue;
		UINT w = 0, h = 0;
		frame->GetSize(&w, &h);
		if (w * h > bestArea) { bestArea = w * h; best = i; }
		frame->Release();
	}

	IWICBitmapFrameDecode* frame = nullptr;
	hr = decoder->GetFrame(best, &frame);
	if (FAILED(hr) || !frame)
	{
		decoder->Release();
		factory->Release();
		error = L"取帧失败";
		return false;
	}

	IWICFormatConverter* converter = nullptr;
	hr = factory->CreateFormatConverter(&converter);
	if (FAILED(hr) || !converter)
	{
		frame->Release();
		decoder->Release();
		factory->Release();
		error = L"像素格式转换器创建失败";
		return false;
	}

	hr = converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
		nullptr, 0.0, WICBitmapPaletteTypeCustom);
	if (FAILED(hr))
	{
		converter->Release();
		frame->Release();
		decoder->Release();
		factory->Release();
		error = L"像素格式转换失败（预乘 BGRA）";
		return false;
	}

	UINT w = 0, h = 0;
	converter->GetSize(&w, &h);
	if (w == 0 || h == 0 || w > 8192 || h > 8192)
	{
		converter->Release();
		frame->Release();
		decoder->Release();
		factory->Release();
		error = L"图像尺寸超出范围（上限 8192）";
		return false;
	}

	out.frames.clear();
	out.frames.resize(1);
	out.frames[0].bgra.resize((size_t)w * h * 4);
	hr = converter->CopyPixels(nullptr, w * 4, (UINT)out.frames[0].bgra.size(), out.frames[0].bgra.data());
	if (FAILED(hr))
	{
		converter->Release();
		frame->Release();
		decoder->Release();
		factory->Release();
		error = L"像素拷贝失败";
		return false;
	}
	out.frames[0].delayMs = 0;
	out.width = (int)w;
	out.height = (int)h;

	converter->Release();
	frame->Release();
	decoder->Release();
	factory->Release();
	return true;
}

// ---------------------------------------------------------------- GIF
static int GifReadThunk(GifFileType* gif, GifByteType* buffer, int count)
{
	HANDLE file = (HANDLE)gif->UserData;
	DWORD got = 0;
	if (!ReadFile(file, buffer, (DWORD)count, &got, nullptr)) return 0;
	return (int)got;
}

static bool DecodeWithGifLib(const std::wstring& path, ImageAsset& out, std::wstring& error)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
	{
		error = L"文件无法打开";
		return false;
	}

	int code = 0;
	GifFileType* gif = DGifOpen(file, GifReadThunk, &code);
	if (!gif)
	{
		CloseHandle(file);
		error = L"GIF 解析失败";
		return false;
	}
	if (DGifSlurp(gif) != GIF_OK || gif->ImageCount <= 0 || !gif->SavedImages)
	{
		DGifCloseFile(gif, &code);
		CloseHandle(file);
		error = L"GIF 解码失败";
		return false;
	}

	int width = gif->SWidth;
	int height = gif->SHeight;
	if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
	{
		DGifCloseFile(gif, &code);
		CloseHandle(file);
		error = L"GIF 尺寸非法";
		return false;
	}

	int frameCount = ClampFrames(gif->ImageCount);
	std::vector<uint8_t> canvas((size_t)width * height * 4, 0);   // RGBA
	std::vector<uint8_t> saved;
	out.frames.clear();
	out.frames.reserve(frameCount);

	int previousDisposal = 0;
	RECT previousRect = { 0, 0, 0, 0 };

	auto applyTransparencyKey = [&](std::vector<uint8_t>& buf)
	{
		for (size_t i = 0; i + 3 < buf.size(); i += 4)
		{
			uint32_t a = buf[i + 3];
			buf[i + 0] = (uint8_t)((buf[i + 0] * a + 127) / 255);
			buf[i + 1] = (uint8_t)((buf[i + 1] * a + 127) / 255);
			buf[i + 2] = (uint8_t)((buf[i + 2] * a + 127) / 255);
		}
	};

	for (int index = 0; index < frameCount; index++)
	{
		SavedImage& image = gif->SavedImages[index];
		GifImageDesc& desc = image.ImageDesc;

		GraphicsControlBlock gcb = {};
		bool hasGcb = DGifSavedExtensionToGCB(gif, index, &gcb) == GIF_OK;
		int delayMs = BrowserDelay(hasGcb ? gcb.DelayTime * 10 : 0, 100);
		int disposal = hasGcb ? gcb.DisposalMode : 0;
		int transparent = (hasGcb && gcb.TransparentColor >= 0) ? gcb.TransparentColor : -1;

		// 上一帧的处置方式要在本帧绘制前后各生效一次
		if (index > 0)
		{
			if (previousDisposal == 2)   // DISPOSE_BACKGROUND
			{
				for (int y = previousRect.top; y < previousRect.bottom; y++)
				{
					if (y < 0 || y >= height) continue;
					uint8_t* row = canvas.data() + (size_t)y * width * 4;
					for (int x = previousRect.left; x < previousRect.right; x++)
					{
						if (x < 0 || x >= width) continue;
						row[x * 4 + 0] = row[x * 4 + 1] = row[x * 4 + 2] = row[x * 4 + 3] = 0;
					}
				}
			}
			else if (previousDisposal == 3)   // DISPOSE_PREVIOUS
			{
				canvas = saved;
			}
		}

		if (disposal == 3) saved = canvas;

		ColorMapObject* map = desc.ColorMap ? desc.ColorMap : gif->SColorMap;
		if (map && image.RasterBits)
		{
			for (int y = 0; y < desc.Height; y++)
			{
				int cy = desc.Top + y;
				if (cy < 0 || cy >= height) continue;
				const GifByteType* src = image.RasterBits + (size_t)y * desc.Width;
				uint8_t* dst = canvas.data() + (size_t)cy * width * 4;
				for (int x = 0; x < desc.Width; x++)
				{
					int cx = desc.Left + x;
					if (cx < 0 || cx >= width) continue;
					int colorIndex = src[x];
					if (colorIndex == transparent) continue;
					if (colorIndex < 0 || colorIndex >= map->ColorCount) continue;
					GifColorType entry = map->Colors[colorIndex];
					uint8_t* p = dst + (size_t)cx * 4;
					p[0] = entry.Red;
					p[1] = entry.Green;
					p[2] = entry.Blue;
					p[3] = 255;
				}
			}
		}

		ImageFrame frame;
		frame.bgra = canvas;
		// giflib 的 canvas 是 RGBA，改成预乘 BGRA 需要先交换 R/B
		for (size_t i = 0; i + 3 < frame.bgra.size(); i += 4)
		{
			uint8_t r = frame.bgra[i + 0];
			frame.bgra[i + 0] = frame.bgra[i + 2];
			frame.bgra[i + 2] = r;
		}
		applyTransparencyKey(frame.bgra);
		frame.delayMs = delayMs;
		out.frames.push_back(std::move(frame));

		previousDisposal = disposal;
		previousRect = { desc.Left, desc.Top, desc.Left + desc.Width, desc.Top + desc.Height };
	}

	out.width = width;
	out.height = height;

	DGifCloseFile(gif, &code);
	CloseHandle(file);
	return true;
}

// ---------------------------------------------------------------- WebP
static bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& data)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER size = {};
	if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > (64LL << 20))
	{
		CloseHandle(file);
		return false;
	}
	data.resize((size_t)size.QuadPart);
	DWORD got = 0;
	DWORD total = 0;
	while (total < data.size() && ReadFile(file, data.data() + total, (DWORD)(data.size() - total), &got, nullptr) && got > 0)
		total += got;
	CloseHandle(file);
	return total == data.size();
}

static bool DecodeWithWebP(const std::wstring& path, ImageAsset& out, std::wstring& error)
{
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(path, bytes))
	{
		error = L"WebP 文件读取失败";
		return false;
	}

	WebPData data = { bytes.data(), bytes.size() };
	WebPAnimDecoderOptions options;
	if (!WebPAnimDecoderOptionsInit(&options))
	{
		error = L"WebP 解码参数初始化失败";
		return false;
	}
	options.color_mode = MODE_bgrA;      // 预乘 BGRA
	options.use_threads = 1;

	WebPAnimDecoder* decoder = WebPAnimDecoderNew(&data, &options);
	if (!decoder)
	{
		error = L"WebP 解析失败";
		return false;
	}

	WebPAnimInfo info = {};
	if (!WebPAnimDecoderGetInfo(decoder, &info) || info.canvas_width == 0 || info.canvas_height == 0)
	{
		WebPAnimDecoderDelete(decoder);
		error = L"WebP 画布信息缺失";
		return false;
	}
	if (info.canvas_width > 8192 || info.canvas_height > 8192)
	{
		WebPAnimDecoderDelete(decoder);
		error = L"WebP 尺寸超出范围";
		return false;
	}

	out.frames.clear();
	out.width = (int)info.canvas_width;
	out.height = (int)info.canvas_height;

	int previousTimestamp = 0;
	int lastDelay = 0;
	uint8_t* buffer = nullptr;
	int timestamp = 0;
	while (WebPAnimDecoderGetNext(decoder, &buffer, &timestamp) && buffer)
	{
		if ((int)out.frames.size() >= ClampFrames((int)info.frame_count))
		{
			int delay = timestamp - previousTimestamp;
			if (delay > 0 && !out.frames.empty()) out.frames.back().delayMs = BrowserDelay(delay, lastDelay);
			break;
		}
		ImageFrame frame;
		size_t bytesPerFrame = (size_t)out.width * out.height * 4;
		frame.bgra.assign(buffer, buffer + bytesPerFrame);
		frame.delayMs = BrowserDelay(timestamp - previousTimestamp, lastDelay);
		lastDelay = frame.delayMs;
		previousTimestamp = timestamp;
		out.frames.push_back(std::move(frame));
	}

	if (out.frames.empty())
	{
		WebPAnimDecoderDelete(decoder);
		error = L"WebP 未取到任何帧";
		return false;
	}
	WebPAnimDecoderDelete(decoder);
	return true;
}

// ---------------------------------------------------------------- 对外
// 原图副本进 assets：优先保留用户自己的文件名（面板上显示 a.gif 比显示一串哈希有用得多），
// 只有同名文件内容不同时才追加内容哈希后缀，绝不覆盖别的素材（D2）。
static std::wstring FileStem(const std::wstring& path)
{
	const wchar_t* base = path.c_str();
	for (const wchar_t* p = path.c_str(); *p; ++p)
		if (*p == L'\\' || *p == L'/') base = p + 1;
	std::wstring name = base;
	size_t dot = name.find_last_of(L'.');
	if (dot != std::wstring::npos && dot > 0) name.resize(dot);
	return name;
}

static std::wstring SanitizeStem(const std::wstring& input)
{
	std::wstring out;
	for (wchar_t ch : input)
	{
		if (ch < 32) continue;
		if (wcschr(L"<>:\"/\\|?*", ch)) continue;
		out.push_back(ch == L' ' ? L'_' : ch);
		if (out.size() >= 40) break;
	}
	while (!out.empty() && (out.back() == L'.' || out.back() == L'_')) out.pop_back();
	return out;
}

static uint64_t HashFile(const std::wstring& path)
{
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(path, bytes)) return 0;
	uint64_t hash = 1469598103934665603ULL;
	for (uint8_t byte : bytes)
	{
		hash ^= byte;
		hash *= 1099511628211ULL;
	}
	return hash;
}

static bool CacheAssetCopy(const std::wstring& path, const std::wstring& ext)
{
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(path, bytes)) return false;
	if (bytes.empty()) return false;

	uint64_t hash = 1469598103934665603ULL;
	for (uint8_t byte : bytes)
	{
		hash ^= byte;
		hash *= 1099511628211ULL;
	}

	std::wstring stem = SanitizeStem(FileStem(path));
	if (stem.empty()) stem = L"asset";

	EnsureAppDirectories();
	std::wstring dir = AppDataDirectory() + L"\\assets\\";
	std::wstring target = dir + stem;
	if (!ext.empty()) target += L"." + ext;
	if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		if (HashFile(target) == hash) { g_lastAssetCopyPath = target; return true; }   // 同一份素材，复用
		wchar_t suffix[16] = {};
		swprintf_s(suffix, L"~%06llx", (unsigned long long)(hash & 0xFFFFFF));
		target = dir + stem + suffix;
		if (!ext.empty()) target += L"." + ext;
	}
	if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES)
	{
		if (!CopyFileW(path.c_str(), target.c_str(), FALSE)) return false;
	}
	g_lastAssetCopyPath = target;
	return true;
}

bool LoadImageAsset(const std::wstring& path, std::wstring& error)
{
	error.clear();
	ImageAsset loaded;
	loaded.fullPath = path;
	size_t slash = path.find_last_of(L"\\/");
	loaded.fileName = (slash == std::wstring::npos) ? path : path.substr(slash + 1);

	std::wstring ext = LowerExtension(path);
	bool ok = false;
	if (ext == L"gif") ok = DecodeWithGifLib(path, loaded, error);
	else if (ext == L"webp") ok = DecodeWithWebP(path, loaded, error);
	else if (ext == L"png" || ext == L"jpg" || ext == L"jpeg" || ext == L"bmp" ||
	         ext == L"ico" || ext == L"tif" || ext == L"tiff")
		ok = DecodeWithWIC(path, loaded, error);
	else
	{
		error = L"不支持的格式：" + ext;
		return false;
	}

	if (!ok) return false;
	if (loaded.frames.empty() || loaded.width <= 0 || loaded.height <= 0)
	{
		error = L"解码结果为空";
		return false;
	}

	// 全透明或空帧修正：至少保证一帧
	g_asset = std::move(loaded);
	g_assetFrame = 0;
	g_lastAssetCopyPath.clear();
	CacheAssetCopy(path, ext);
	return true;
}

bool PickImageFile(HWND owner, std::wstring& path)
{
	wchar_t buffer[MAX_PATH * 2] = {};
	OPENFILENAMEW ofn = { sizeof(ofn) };
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = L"图像素材 (*.gif;*.png;*.jpg;*.jpeg;*.bmp;*.ico;*.tif;*.tiff;*.webp)\0"
	                  L"*.gif;*.png;*.jpg;*.jpeg;*.bmp;*.ico;*.tif;*.tiff;*.webp\0"
	                  L"所有文件 (*.*)\0*.*\0\0";
	ofn.lpstrFile = buffer;
	ofn.nMaxFile = MAX_PATH * 2;
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetOpenFileNameW(&ofn)) return false;
	path = buffer;
	return true;
}

// ---------------------------------------------------------------- 绘制
