// p3_compose.cpp - 箭头矢量光栅化（4×4 超采样覆盖抗锯齿）+ 背景/旁侧动画/箭头三层合成。
#include "core.h"
#include <cmath>

int g_assetBoxX = 0, g_assetBoxY = 0, g_assetBoxW = 0, g_assetBoxH = 0;
int g_previewX = 0, g_previewY = 0;
double g_previewZoom = 0.0;

CanvasResult g_canvas;
int g_canvasFrame = 0;

enum ShapeKind
{
	ShapePointer,
	ShapeIBeam,
	ShapeDoubleH,
	ShapeDoubleV,
	ShapeDoubleNWSE,
	ShapeDoubleNESW,
	ShapeFourWay,
	ShapeRing,
	ShapeCross,
	ShapeUpArrow,
	ShapeNo
};

// 形态按注册表角色名匹配 —— 绝不能用数组下标，kRoles 的顺序不是注册表的顺序
static ShapeKind ShapeForRole(int roleIndex)
{
	if (roleIndex < 0 || roleIndex >= kRoleCount) return ShapePointer;
	const wchar_t* name = kRoles[roleIndex].regName;
	if (!name) return ShapePointer;
	if (!wcscmp(name, L"Wait")) return ShapeRing;
	if (!wcscmp(name, L"Crosshair")) return ShapeCross;
	if (!wcscmp(name, L"IBeam")) return ShapeIBeam;
	if (!wcscmp(name, L"No")) return ShapeNo;
	if (!wcscmp(name, L"SizeNS")) return ShapeDoubleV;
	if (!wcscmp(name, L"UpArrow")) return ShapeUpArrow;
	if (!wcscmp(name, L"SizeWE")) return ShapeDoubleH;
	if (!wcscmp(name, L"SizeNWSE")) return ShapeDoubleNWSE;
	if (!wcscmp(name, L"SizeNESW")) return ShapeDoubleNESW;
	if (!wcscmp(name, L"SizeAll")) return ShapeFourWay;
	return ShapePointer;      // Arrow / AppStarting / Hand / NWPen / Help / Pin / Person
}

// 各形态在画布里的占位，按 Windows 自带光标实测比例（32px 画布时）：箭头 12×20、I 型 10×18、
// 水平双向 20×11、四向/斜向 20×20。返回值是相对画布短边的比例。
static void ShapeBoxFraction(ShapeKind kind, double& wFrac, double& hFrac)
{
	switch (kind)
	{
	case ShapePointer:   wFrac = 0.375; hFrac = 0.625; return;
	case ShapeUpArrow:   wFrac = 0.34;  hFrac = 0.625; return;
	case ShapeIBeam:     wFrac = 0.31;  hFrac = 0.56;  return;
	case ShapeDoubleH:   wFrac = 0.625; hFrac = 0.34;  return;
	case ShapeDoubleV:   wFrac = 0.34;  hFrac = 0.625; return;
	case ShapeDoubleNWSE:
	case ShapeDoubleNESW:
	case ShapeFourWay:
	case ShapeCross:     wFrac = 0.625; hFrac = 0.625; return;
	case ShapeRing:
	case ShapeNo:        wFrac = 0.56;  hFrac = 0.56;  return;
	default:             wFrac = 0.375; hFrac = 0.625; return;
	}
}

// ---------------------------------------------------------------- 形状内判定
static bool InsidePolygon(const double* pts, int count, double x, double y)
{
	bool inside = false;
	for (int i = 0, j = count - 1; i < count; j = i++)
	{
		double xi = pts[i * 2], yi = pts[i * 2 + 1];
		double xj = pts[j * 2], yj = pts[j * 2 + 1];
		if (((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / (yj - yi + 1e-12) + xi))
			inside = !inside;
	}
	return inside;
}

static bool InsideDoubleArrow(double angleDeg, double x, double y)
{
	// 归一化坐标里 0..1，先绕中心反向旋转到水平双向箭头。
	double rad = -angleDeg * 3.14159265358979 / 180.0;
	double dx = x - 0.5, dy = y - 0.5;
	double rx = dx * std::cos(rad) - dy * std::sin(rad) + 0.5;
	double ry = dx * std::sin(rad) + dy * std::cos(rad) + 0.5;
	if (rx < 0 || rx > 1 || ry < 0 || ry > 1) return false;
	// 双向箭头：细杆 + 两端箭头。杆太粗会让四向形态里两枚箭头糊成一个菱形，
	// 所以杆宽 0.42–0.58、箭头底座 0.18–0.82。
	static const double pts[] =
	{
		0.00, 0.50,
		0.34, 0.18,
		0.34, 0.42,
		0.66, 0.42,
		0.66, 0.18,
		1.00, 0.50,
		0.66, 0.82,
		0.66, 0.58,
		0.34, 0.58,
		0.34, 0.82
	};
	return InsidePolygon(pts, 10, rx, ry);
}

static bool InsideShape(ShapeKind kind, double x, double y)
{
	if (x < 0 || x > 1 || y < 0 || y > 1) return false;
	switch (kind)
	{
	case ShapePointer:
	{
		static const double pts[] =
		{
			0.00, 0.00,
			0.00, 0.86,
			0.40, 0.65,
			0.60, 0.97,
			0.82, 0.86,
			0.60, 0.54,
			1.00, 0.54
		};
		return InsidePolygon(pts, 7, x, y);
	}
	case ShapeIBeam:
		return (std::fabs(x - 0.5) < 0.09) ||
			(y > 0.00 && y < 0.14 && x > 0.22 && x < 0.78) ||
			(y > 0.86 && y < 1.00 && x > 0.22 && x < 0.78);
	case ShapeDoubleH:
		return InsideDoubleArrow(0.0, x, y);
	case ShapeDoubleV:
		return InsideDoubleArrow(90.0, x, y);
	case ShapeDoubleNWSE:
		return InsideDoubleArrow(45.0, x, y);
	case ShapeDoubleNESW:
		return InsideDoubleArrow(-45.0, x, y);
	case ShapeFourWay:
	{
		// 四向移动：十字细杆 + 四枚小箭头。直接用「水平双向 ∪ 垂直双向」会糊成一个菱形，
		// 所以这里显式拼：两根杆加四个三角头。
		const double half = 0.055;
		bool barV = std::fabs(x - 0.5) < half && y > 0.20 && y < 0.80;
		bool barH = std::fabs(y - 0.5) < half && x > 0.20 && x < 0.80;
		static const double left[] = { 0.02, 0.50, 0.22, 0.33, 0.22, 0.67 };
		static const double right[] = { 0.98, 0.50, 0.78, 0.33, 0.78, 0.67 };
		static const double top[] = { 0.50, 0.02, 0.33, 0.22, 0.67, 0.22 };
		static const double bottom[] = { 0.50, 0.98, 0.33, 0.78, 0.67, 0.78 };
		return barV || barH ||
			InsidePolygon(left, 3, x, y) || InsidePolygon(right, 3, x, y) ||
			InsidePolygon(top, 3, x, y) || InsidePolygon(bottom, 3, x, y);
	}
	case ShapeRing:
	case ShapeNo:
	{
		double dx = x - 0.5, dy = y - 0.5;
		double r = std::sqrt(dx * dx + dy * dy);
		bool ring = r > 0.33 && r < 0.47;
		if (kind == ShapeNo)
		{
			// 斜杠：到 45° 线段的距离
			double t = (dx + dy) * 0.5;
			if (std::fabs(t) > 0.42) return ring;
			double odx = dx - t, ody = dy - t;
			double dist = std::sqrt(odx * odx + ody * ody);
			return ring || dist < 0.05;
		}
		return ring;
	}
	case ShapeCross:
		// 十字准星：Windows 的 Cross 是细十字，不是粗加号
		return (std::fabs(x - 0.5) < 0.035 && y > 0.02 && y < 0.98) ||
			(std::fabs(y - 0.5) < 0.035 && x > 0.02 && x < 0.98);
	case ShapeUpArrow:
	{
		static const double pts[] =
		{
			0.50, 0.00,
			0.14, 0.32,
			0.42, 0.32,
			0.42, 1.00,
			0.58, 1.00,
			0.58, 0.32,
			0.86, 0.32
		};
		return InsidePolygon(pts, 7, x, y);
	}
	}
	return false;
}

static void RasterizeMask(ShapeKind kind, const RECT& box, int width, int height, double scale, std::vector<uint8_t>& mask)
{
	mask.assign((size_t)width * height, 0);
	if (box.right <= box.left || box.bottom <= box.top) return;
	const int subsamples = 4;
	for (int py = 0; py < height; py++)
	{
		for (int px = 0; px < width; px++)
		{
			int hits = 0;
			for (int sy = 0; sy < subsamples; sy++)
			{
				for (int sx = 0; sx < subsamples; sx++)
				{
					double gx = px + (sx + 0.5) / subsamples;
					double gy = py + (sy + 0.5) / subsamples;
					double u = (gx - box.left) / (box.right - box.left);
					double v = (gy - box.top) / (box.bottom - box.top);
					u = 0.5 + (u - 0.5) / scale;
					v = 0.5 + (v - 0.5) / scale;
					if (InsideShape(kind, u, v)) hits++;
				}
			}
			mask[(size_t)py * width + px] = (uint8_t)(hits * 255 / (subsamples * subsamples));
		}
	}
}

// ---------------------------------------------------------------- 合成基础
static void BlendSolid(std::vector<uint8_t>& dst, const std::vector<uint8_t>& mask, COLORREF color, int width, int height)
{
	uint8_t r = GetRValue(color), g = GetGValue(color), b = GetBValue(color);
	for (size_t i = 0, n = (size_t)width * height; i < n; i++)
	{
		uint32_t a = mask[i];
		if (!a) continue;
		uint8_t* p = dst.data() + i * 4;
		uint32_t inv = 255 - a;
		p[0] = (uint8_t)((b * a + p[0] * inv + 127) / 255);
		p[1] = (uint8_t)((g * a + p[1] * inv + 127) / 255);
		p[2] = (uint8_t)((r * a + p[2] * inv + 127) / 255);
		p[3] = (uint8_t)((255 * a + p[3] * inv + 127) / 255);
	}
}

// 最近邻：像素边界干净，放大后是硬边方块，不会糊成一片。光标/像素画用这个。
static bool ScaleNearest(const uint8_t* src, int srcW, int srcH, int dstW, int dstH, std::vector<uint8_t>& dst)
{
	if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) return false;
	dst.assign((size_t)dstW * dstH * 4, 0);
	for (int y = 0; y < dstH; y++)
	{
		int sy = (int)((int64_t)y * srcH / dstH);
		if (sy >= srcH) sy = srcH - 1;
		const uint8_t* row = src + (size_t)sy * srcW * 4;
		uint8_t* out = dst.data() + (size_t)y * dstW * 4;
		for (int x = 0; x < dstW; x++)
		{
			int sx = (int)((int64_t)x * srcW / dstW);
			if (sx >= srcW) sx = srcW - 1;
			memcpy(out + (size_t)x * 4, row + (size_t)sx * 4, 4);
		}
	}
	return true;
}

// 缩小必须按面积平均（盒式滤波）：最近邻缩 255→16 会漏掉绝大多数像素，边缘断成一段段、
// 半透明边糊成脏边——「拖一下看着糊」就是它。放大反过来用最近邻，保持硬边像素。
static bool ScaleArea(const uint8_t* src, int srcW, int srcH, int dstW, int dstH, std::vector<uint8_t>& dst)
{
	if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) return false;
	dst.assign((size_t)dstW * dstH * 4, 0);
	for (int dy = 0; dy < dstH; dy++)
	{
		double y0 = (double)dy * srcH / dstH;
		double y1 = (double)(dy + 1) * srcH / dstH;
		if (y1 <= y0) y1 = y0 + 1e-6;
		int sy0 = (int)y0;
		int sy1 = (int)y1;
		if ((double)sy1 < y1) sy1++;
		if (sy1 > srcH) sy1 = srcH;
		for (int dx = 0; dx < dstW; dx++)
		{
			double x0 = (double)dx * srcW / dstW;
			double x1 = (double)(dx + 1) * srcW / dstW;
			if (x1 <= x0) x1 = x0 + 1e-6;
			int sx0 = (int)x0;
			int sx1 = (int)x1;
			if ((double)sx1 < x1) sx1++;
			if (sx1 > srcW) sx1 = srcW;
			double r = 0, g = 0, b = 0, a = 0, wsum = 0;
			for (int sy = sy0; sy < sy1; sy++)
			{
				double hiY = (double)sy + 1 < y1 ? (double)sy + 1 : y1;
				double loY = (double)sy > y0 ? (double)sy : y0;
				double wy = hiY - loY;
				if (wy <= 0) continue;
				const uint8_t* row = src + (size_t)sy * srcW * 4;
				for (int sx = sx0; sx < sx1; sx++)
				{
					double hiX = (double)sx + 1 < x1 ? (double)sx + 1 : x1;
					double loX = (double)sx > x0 ? (double)sx : x0;
					double wx = hiX - loX;
					if (wx <= 0) continue;
					double w = wx * wy;
					const uint8_t* p = row + (size_t)sx * 4;
					b += p[0] * w; g += p[1] * w; r += p[2] * w; a += p[3] * w;
					wsum += w;
				}
			}
			uint8_t* out = dst.data() + ((size_t)dy * dstW + dx) * 4;
			if (wsum <= 0) { out[0] = out[1] = out[2] = out[3] = 0; continue; }
			auto clampByte = [](double v) { if (v < 0) return 0; if (v > 255) return 255; return (int)(v + 0.5); };
			out[0] = (uint8_t)clampByte(b / wsum);
			out[1] = (uint8_t)clampByte(g / wsum);
			out[2] = (uint8_t)clampByte(r / wsum);
			out[3] = (uint8_t)clampByte(a / wsum);
		}
	}
	return true;
}

// 统一入口：缩小用面积平均，放大/等大用最近邻（像素边界保持硬）
bool ScaleAsset(const uint8_t* src, int srcW, int srcH, int dstW, int dstH, std::vector<uint8_t>& dst)
{
	if (dstW < srcW || dstH < srcH) return ScaleArea(src, srcW, srcH, dstW, dstH, dst);
	return ScaleNearest(src, srcW, srcH, dstW, dstH, dst);
}

static bool ScaleBilinear(const uint8_t* src, int srcW, int srcH, int dstW, int dstH, std::vector<uint8_t>& dst)
{
	if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) return false;
	dst.assign((size_t)dstW * dstH * 4, 0);
	for (int y = 0; y < dstH; y++)
	{
		double sy = ((double)y + 0.5) * srcH / dstH - 0.5;
		if (sy < 0) sy = 0;
		if (sy > srcH - 1) sy = srcH - 1;
		int y0 = (int)sy;
		int y1 = (y0 + 1 < srcH) ? y0 + 1 : y0;
		double fy = sy - y0;
		for (int x = 0; x < dstW; x++)
		{
			double sx = ((double)x + 0.5) * srcW / dstW - 0.5;
			if (sx < 0) sx = 0;
			if (sx > srcW - 1) sx = srcW - 1;
			int x0 = (int)sx;
			int x1 = (x0 + 1 < srcW) ? x0 + 1 : x0;
			double fx = sx - x0;
			const uint8_t* p00 = src + ((size_t)y0 * srcW + x0) * 4;
			const uint8_t* p10 = src + ((size_t)y0 * srcW + x1) * 4;
			const uint8_t* p01 = src + ((size_t)y1 * srcW + x0) * 4;
			const uint8_t* p11 = src + ((size_t)y1 * srcW + x1) * 4;
			uint8_t* out = dst.data() + ((size_t)y * dstW + x) * 4;
			for (int c = 0; c < 4; c++)
			{
				double top = p00[c] * (1 - fx) + p10[c] * fx;
				double bottom = p01[c] * (1 - fx) + p11[c] * fx;
				double value = top * (1 - fy) + bottom * fy;
				out[c] = (uint8_t)(value + 0.5);
			}
		}
	}
	return true;
}

// 预乘 BGRA 直接叠加：dst = src + dst*(1-srcA)
static void BlendLayer(std::vector<uint8_t>& dst, int dstW, int dstH, const std::vector<uint8_t>& src,
	int srcW, int srcH, int atX, int atY)
{
	for (int y = 0; y < srcH; y++)
	{
		int dy = atY + y;
		if (dy < 0 || dy >= dstH) continue;
		for (int x = 0; x < srcW; x++)
		{
			int dx = atX + x;
			if (dx < 0 || dx >= dstW) continue;
			const uint8_t* s = src.data() + ((size_t)y * srcW + x) * 4;
			uint8_t* d = dst.data() + ((size_t)dy * dstW + dx) * 4;
			uint32_t a = s[3];
			if (!a) continue;
			uint32_t inv = 255 - a;
			d[0] = (uint8_t)(s[0] + (d[0] * inv + 127) / 255);
			d[1] = (uint8_t)(s[1] + (d[1] * inv + 127) / 255);
			d[2] = (uint8_t)(s[2] + (d[2] * inv + 127) / 255);
			d[3] = (uint8_t)(a + (d[3] * inv + 127) / 255);
		}
	}
}

// ---------------------------------------------------------------- 素材缓存
static ImageAsset s_bg;
static std::wstring s_bgPath;
static std::wstring s_bgError;

static ImageAsset s_anim;
static std::wstring s_animPath;
static std::wstring s_animError;

static ImageAsset s_arrow;
static std::wstring s_arrowPath;
static std::wstring s_arrowError;

static bool LoadCached(const std::wstring& path, ImageAsset& asset, std::wstring& cachedPath, std::wstring& cachedError)
{
	if (path.empty()) return false;
	if (path == cachedPath && asset.valid()) return true;
	cachedPath = path;
	asset = ImageAsset();
	cachedError.clear();
	if (!LoadImageAsset(path, cachedError)) return false;
	asset = g_asset;          // 解码结果落在全局 g_asset，这里必须搬进层缓存
	return asset.valid();
}

static void ResetLayerCaches()
{
	s_bgPath.clear(); s_bgError.clear(); s_bg = ImageAsset();
	s_animPath.clear(); s_animError.clear(); s_anim = ImageAsset();
	s_arrowPath.clear(); s_arrowError.clear(); s_arrow = ImageAsset();
}

// ---------------------------------------------------------------- 合成
static bool ComposeRole(int roleIndex, int width, int height, CanvasResult& out, std::wstring& error)
{
	error.clear();
	out = CanvasResult();

	if (width < 16 || width > 256 || height < 16 || height > 256)
	{
		error = L"输出尺寸越界（16–256）";
		return false;
	}
	if (roleIndex < 0 || roleIndex >= kRoleCount)
	{
		error = L"光标类型越界";
		return false;
	}

	RoleState& role = g_roles[roleIndex];
	bool hasBg = role.configured && !role.backgroundPath.empty()
		&& LoadCached(role.backgroundPath, s_bg, s_bgPath, s_bgError);
	bool hasAnim = role.configured && !role.animationPath.empty()
		&& LoadCached(role.animationPath, s_anim, s_animPath, s_animError);

	bool hasArrowAsset = role.useAssetAsArrow && !role.arrowPath.empty()
		&& LoadCached(role.arrowPath, s_arrow, s_arrowPath, s_arrowError);

	ShapeKind kind = ShapeForRole(roleIndex);
	double wFrac = 0.375, hFrac = 0.625;
	ShapeBoxFraction(kind, wFrac, hFrac);

	// 箭头/形态是「1 档的样子」，恒定成绝对像素：32 基准 → 12×20。画布再大也不放大它，
	// 大画布只让旁侧动画变大（用户口径：1 档保持，动画能变大）。
	int shortSide = width < height ? width : height;
	const int kShapeBase = 32;   // 1 档基准像素，写死，不跟画布联动
	int arrowW = (int)(kShapeBase * wFrac + 0.5);
	int arrowH = (int)(kShapeBase * hFrac + 0.5);
	if (arrowW < 4) arrowW = 4;
	if (arrowH < 4) arrowH = 4;
	if (arrowW > shortSide) arrowW = shortSide;
	if (arrowH > shortSide) arrowH = shortSide;
	if (arrowW < 4) arrowW = 4;
	if (arrowH < 4) arrowH = 4;
	if (arrowW > width) arrowW = width;
	if (arrowH > height) arrowH = height;
	RECT arrowBox = { 0, 0, arrowW, arrowH };
	if (kind != ShapePointer)
	{
		int cx = (width - arrowW) / 2;
		int cy = (height - arrowH) / 2;
		arrowBox = { cx, cy, cx + arrowW, cy + arrowH };
	}

	// 深色描边用原包围盒，白色内芯按固定像素内缩：描边宽度与光标尺寸无关（16px 也看得见），
	// 且内芯永远在画布内，不会被裁。之前把白色做得比深色大，边缘只剩一圈脏兮兮的过渡。
	std::vector<uint8_t> maskDark, maskLight;
	int inset = (arrowBox.bottom - arrowBox.top) <= 32 ? 1 : 2;
	RECT lightBox = { arrowBox.left + inset, arrowBox.top + inset,
		arrowBox.right - inset, arrowBox.bottom - inset };
	if (lightBox.right - lightBox.left < 3) lightBox = arrowBox;
	if (lightBox.bottom - lightBox.top < 3) lightBox = arrowBox;
	RasterizeMask(kind, arrowBox, width, height, 1.0, maskDark);
	RasterizeMask(kind, lightBox, width, height, 1.0, maskLight);

	// 帧数
	int bgFrames = hasBg ? s_bg.FrameCount() : 1;
	int animFrames = hasAnim ? s_anim.FrameCount() : 1;
	int arrowFrames = hasArrowAsset ? s_arrow.FrameCount() : 1;
	int frameCount = bgFrames;
	if (animFrames > frameCount) frameCount = animFrames;
	if (arrowFrames > frameCount) frameCount = arrowFrames;
	if (frameCount > 120) frameCount = 120;

	// 时间轴 = 帧数最多的那一层。每一帧的时长取它自己那一帧的延迟：GIF/WebP 都可能是变速的
	// （慢几帧、快几帧），拿「第一帧的时长」代表整片会把变速播成匀速，这就是之前两头速度对不上的一半原因。
	const ImageAsset* clockLayer = nullptr;
	if (hasAnim && animFrames >= bgFrames && animFrames >= arrowFrames) clockLayer = &s_anim;
	else if (hasBg && bgFrames >= arrowFrames) clockLayer = &s_bg;
	else if (hasArrowAsset) clockLayer = &s_arrow;

	auto delayAt = [&](int index) -> int
	{
		int delay = 0;
		if (clockLayer && !clockLayer->frames.empty())
			delay = clockLayer->frames[(size_t)index % clockLayer->frames.size()].delayMs;
		if (delay <= 0) delay = 100;
		if (delay > 1000) delay = 1000;
		return delay;
	};

	// 素材当箭头时按比例装进箭头包围盒，居中
	int assetArrowW = arrowBox.right - arrowBox.left;
	int assetArrowH = arrowBox.bottom - arrowBox.top;
	int assetArrowX = arrowBox.left;
	int assetArrowY = arrowBox.top;
	if (hasArrowAsset)
	{
		double fitW = (double)assetArrowW / s_arrow.width;
		double fitH = (double)assetArrowH / s_arrow.height;
		double fit = fitW < fitH ? fitW : fitH;
		int w = (int)(s_arrow.width * fit + 0.5);
		int h = (int)(s_arrow.height * fit + 0.5);
		if (w < 1) w = 1;
		if (h < 1) h = 1;
		assetArrowX = arrowBox.left + (assetArrowW - w) / 2;
		assetArrowY = arrowBox.top + (assetArrowH - h) / 2;
		assetArrowW = w;
		assetArrowH = h;
	}

	// 旁侧动画几何
	int animW = 0, animH = 0, animX = 0, animY = 0;
	if (hasAnim)
	{
		// 素材尺寸是绝对像素（长边），跟画布/档位无关：填 200 就是 200px，换画布也不会变。
		int srcLong = s_anim.width > s_anim.height ? s_anim.width : s_anim.height;
		if (srcLong < 1) srcLong = 1;
		int longPx = role.assetPx;
		if (longPx <= 0)
		{
			// 自动：旧配置（百分比口径）先换算成像素，否则退回「不超过半画布、也不超过原图」
			int half = shortSide / 2;
			if (half < 1) half = 1;
			if (role.assetScalePct > 0 && role.assetScalePct != 100)
				longPx = (int)(shortSide * role.assetScalePct / 100.0 + 0.5);
			else
				longPx = srcLong < half ? srcLong : half;
			if (longPx < 8) longPx = 8;
		}
		role.assetPx = longPx;   // 就地固定，界面显示的就是这个数
		double k = (double)longPx / (double)srcLong;
		animW = (int)(s_anim.width * k + 0.5);
		animH = (int)(s_anim.height * k + 0.5);
		if (animW < 1) animW = 1;
		if (animH < 1) animH = 1;
		// 默认间距固定 8px：界面里的「距箭头」已删（位置能直接拖，间距没有单独存在的意义），
		// role.gapPx 只留读写兼容，不参与计算。
		const int gap = 8;
		int ax = arrowBox.left, ay = arrowBox.top, aw = arrowBox.right - arrowBox.left, ah = arrowBox.bottom - arrowBox.top;
		switch (role.anchor)
		{
		case 0: animX = ax - animW - gap; animY = ay - animH - gap; break;
		case 1: animX = ax + (aw - animW) / 2; animY = ay - animH - gap; break;
		case 2: animX = ax + aw + gap; animY = ay - animH - gap; break;
		case 3: animX = ax - animW - gap; animY = ay + (ah - animH) / 2; break;
		case 4: animX = ax + (aw - animW) / 2; animY = ay + (ah - animH) / 2; break;
		case 5: animX = ax + aw + gap; animY = ay + (ah - animH) / 2; break;
		case 6: animX = ax - animW - gap; animY = ay + ah + gap; break;
		case 7: animX = ax + (aw - animW) / 2; animY = ay + ah + gap; break;
		default: animX = ax + aw + gap; animY = ay + ah + gap; break;
		}
		animX += role.offsetX;
		animY += role.offsetY;
		// 兜底：用户没手动移动过时把动画完整留在画布内（否则默认构图会看不见）；
		// 一旦用户拖过（offsetX/offsetY 非 0），就按他的位置原样合成——超出画布的部分直接被裁掉，
		// 这就是「截断」：能把素材拖到 256×256 之外，只留想露出的那块。
		if (role.offsetX == 0 && role.offsetY == 0)
		{
			if (animX + animW > width) animX = width - animW;
			if (animX < 0) animX = 0;
			if (animY + animH > height) animY = height - animH;
			if (animY < 0) animY = 0;
		}
	}

	// 记下旁侧素材在画布里的落点：预览要在这个范围上画一圈虚线框，否则透明素材看不出边界
	g_assetBoxW = hasAnim ? animW : 0;
	g_assetBoxH = hasAnim ? animH : 0;
	g_assetBoxX = hasAnim ? animX : 0;
	g_assetBoxY = hasAnim ? animY : 0;

	out.width = width;
	out.height = height;
	// 箭头的热点在箭头尖（左上角）；向上箭头在箭头顶端；其余对称形态在画布正中
	if (kind == ShapePointer)
	{
		out.hotspotX = arrowBox.left;
		out.hotspotY = arrowBox.top;
	}
	else if (kind == ShapeUpArrow)
	{
		out.hotspotX = (arrowBox.left + arrowBox.right) / 2;
		out.hotspotY = arrowBox.top;
	}
	else
	{
		out.hotspotX = width / 2;
		out.hotspotY = height / 2;
	}
	out.frames.reserve(frameCount);

	for (int index = 0; index < frameCount; index++)
	{
		CanvasFrame frame;
		frame.bgra.assign((size_t)width * height * 4, 0);

		// 1) 背景：铺满画布（锁定只锁形态，背景与动画一样跟着画布走）
		if (hasBg)
		{
			const ImageFrame& src = s_bg.frames[index % bgFrames];
			int bgBase = width;
			double coverScale = (double)bgBase / s_bg.width;
			if ((double)bgBase / s_bg.height > coverScale) coverScale = (double)bgBase / s_bg.height;
			int bw = (int)(s_bg.width * coverScale + 0.5);
			int bh = (int)(s_bg.height * coverScale + 0.5);
			std::vector<uint8_t> scaled;
			if (ScaleBilinear(src.bgra.data(), s_bg.width, s_bg.height, bw, bh, scaled))
				BlendLayer(frame.bgra, width, height, scaled, bw, bh, 0, 0);
		}

		// 2) 旁侧动画（采样用最近邻：像素边界干净，放大后是硬边方块而不是糊成一片）
		std::vector<uint8_t> animFrameLayer;
		auto drawAnimation = [&]()
		{
			if (!hasAnim) return;
			const ImageFrame& src = s_anim.frames[index % animFrames];
			if (ScaleAsset(src.bgra.data(), s_anim.width, s_anim.height, animW, animH, animFrameLayer))
				BlendLayer(frame.bgra, width, height, animFrameLayer, animW, animH, animX, animY);
		};

		// 3) 箭头
		auto drawArrow = [&]()
		{
			if (hasArrowAsset)
			{
				const ImageFrame& src = s_arrow.frames[index % arrowFrames];
				std::vector<uint8_t> scaledArrow;
				if (ScaleAsset(src.bgra.data(), s_arrow.width, s_arrow.height, assetArrowW, assetArrowH, scaledArrow))
					BlendLayer(frame.bgra, width, height, scaledArrow, assetArrowW, assetArrowH, assetArrowX, assetArrowY);
			}
			else
			{
				BlendSolid(frame.bgra, maskDark, RGB(28, 28, 28), width, height);
				BlendSolid(frame.bgra, maskLight, RGB(255, 255, 255), width, height);
			}
		};

		// 层序：默认动画盖在箭头上（箭头在背后）；关掉就回到「背景 → 动画 → 箭头」
		if (role.animInFront)
		{
			drawArrow();
			drawAnimation();
		}
		else
		{
			drawAnimation();
			drawArrow();
		}

		frame.delayMs = delayAt(index);
		out.frames.push_back(std::move(frame));
	}

	return true;
}

bool ComposeCanvas(CanvasResult& out, std::wstring& error)
{
	if (!ComposeRole(g.roleIndex, g.outW, g.outH, out, error)) return false;
	g_canvas = out;
	g_canvasFrame = 0;
	return true;
}

bool ComposeRoleForApply(int roleIndex, CanvasResult& out, std::wstring& error)
{
	return ComposeRole(roleIndex, g.outW, g.outH, out, error);
}


// 循环播放：elapsed 毫秒落在第几帧。逐帧时长可以各不相同（变速 GIF / WebP），
// 所以不能用「帧号 × 固定间隔」推，只能按每帧自己的时长累加找区间。
int CanvasFrameAtElapsed(int elapsedMs)
{
	if (!g_canvas.valid()) return 0;
	int count = (int)g_canvas.frames.size();
	if (count <= 1) return 0;

	auto delayAt = [](const CanvasFrame& frame) -> int
	{
		int delay = frame.delayMs;
		if (delay < 1) delay = 1;
		if (delay > 1000) delay = 1000;
		return delay;
	};

	int total = 0;
	for (int i = 0; i < count; i++) total += delayAt(g_canvas.frames[i]);
	if (total <= 0) return 0;

	int t = elapsedMs % total;
	if (t < 0) t += total;
	int acc = 0;
	for (int i = 0; i < count; i++)
	{
		acc += delayAt(g_canvas.frames[i]);
		if (t < acc) return i;
	}
	return count - 1;
}






