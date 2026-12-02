#include "smooth_manga_canvas.h"

#include <QBuffer>
#include <QFont>
#include <QImageReader>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_MAP_WRITE_BIT
#define GL_MAP_WRITE_BIT 0x0002
#endif
#ifndef GL_MAP_INVALIDATE_BUFFER_BIT
#define GL_MAP_INVALIDATE_BUFFER_BIT 0x0008
#endif

namespace duomanga {

namespace {

constexpr const char *kVertShaderSrc =
    "attribute vec2 aPos;\n"
    "attribute vec2 aUv;\n"
    "uniform vec4 uRect;\n"
    "uniform vec4 uUvRect;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    vec2 p = uRect.xy + aPos * uRect.zw;\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "    vUv = uUvRect.xy + aUv * uUvRect.zw;\n"
    "}\n";

// Adreno 610 manga fragment shader:
//   - uIsGray != 0: unpacks 1-byte GL_R8 grayscale texture directly to RGB (4x less VRAM & BW!)
//   - uAntiMoire != 0: 4-tap Rotated-Grid Super-Sampling (RGSS) + trilinear mipmap eliminates
//     halftone screentone shimmer when downscaling high-res scans onto 1200x675
//   - uContrast != 1.0: crisp ink contrast expansion around mid-gray (sharpens faded scans!)
//   - uTintRgb: calibrated warm night color-temperature matrix (6500K / 4500K / 3200K)
constexpr const char *kFragShaderSrc =
    "#ifdef GL_ES\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D uTex;\n"
    "uniform int uIsGray;\n"
    "uniform vec3 uTintRgb;\n"
    "uniform float uContrast;\n"
    "uniform int uAntiMoire;\n"
    "uniform vec2 uMoireStep;\n"
    "varying vec2 vUv;\n"
    "vec3 sampleManga(vec2 uv) {\n"
    "    vec4 s = texture2D(uTex, uv);\n"
    "    return (uIsGray != 0) ? vec3(s.r, s.r, s.r) : s.rgb;\n"
    "}\n"
    "void main() {\n"
    "    vec3 col;\n"
    "    if (uAntiMoire != 0) {\n"
    "        vec2 o1 = vec2( 0.375, -0.125) * uMoireStep;\n"
    "        vec2 o2 = vec2(-0.125, -0.375) * uMoireStep;\n"
    "        vec2 o3 = vec2(-0.375,  0.125) * uMoireStep;\n"
    "        vec2 o4 = vec2( 0.125,  0.375) * uMoireStep;\n"
    "        col = 0.25 * (sampleManga(vUv + o1) + sampleManga(vUv + o2) +\n"
    "                      sampleManga(vUv + o3) + sampleManga(vUv + o4));\n"
    "    } else {\n"
    "        col = sampleManga(vUv);\n"
    "    }\n"
    "    if (uContrast > 1.001) {\n"
    "        col = clamp((col - 0.5) * uContrast + 0.5, 0.0, 1.0);\n"
    "    }\n"
    "    col *= uTintRgb;\n"
    "    gl_FragColor = vec4(col, 1.0);\n"
    "}\n";

QVector3D tintForWarmth(MangaWarmthPreset p) {
    switch (p) {
    case MangaWarmthPreset::Warm4500K:  return QVector3D(1.00f, 0.93f, 0.82f);
    case MangaWarmthPreset::Amber3200K: return QVector3D(0.98f, 0.84f, 0.66f);
    default:                            return QVector3D(1.00f, 1.00f, 1.00f);
    }
}

struct RawPanelBox {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    int width() const { return maxX - minX + 1; }
    int height() const { return maxY - minY + 1; }
    int area() const { return width() * height(); }
};

void splitBoxByGutters(const std::vector<uint8_t> &mask, int gw, int gh,
                       const RawPanelBox &box, int depth, std::vector<RawPanelBox> &out) {
    if (depth >= 3 || (box.width() < gw * 0.22 && box.height() < gh * 0.22)) {
        out.push_back(box);
        return;
    }

    // Check horizontal gutter lines inside box (prefer splitting tall multi-row merges first)
    if (box.height() > gh * 0.36) {
        const int yStart = box.minY + std::max(4, box.height() / 7);
        const int yEnd = box.maxY - std::max(4, box.height() / 7);
        int bestRunY = -1;
        int bestRunLen = 0;
        int curRunStart = -1;
        int curRunLen = 0;
        const int maxAllowedInk = std::max(1, box.width() / 24);
        for (int y = yStart; y <= yEnd; ++y) {
            int ink = 0;
            const uint8_t *row = mask.data() + y * gw;
            for (int x = box.minX; x <= box.maxX; ++x)
                ink += row[x];
            if (ink <= maxAllowedInk) {
                if (curRunStart < 0) curRunStart = y;
                ++curRunLen;
                if (curRunLen > bestRunLen) {
                    bestRunLen = curRunLen;
                    bestRunY = curRunStart + curRunLen / 2;
                }
            } else {
                curRunStart = -1;
                curRunLen = 0;
            }
        }
        if (bestRunLen >= 2 && bestRunY > box.minY + 4 && bestRunY < box.maxY - 4) {
            RawPanelBox top = box;
            top.maxY = bestRunY - 1;
            RawPanelBox bot = box;
            bot.minY = bestRunY + 1;
            splitBoxByGutters(mask, gw, gh, top, depth + 1, out);
            splitBoxByGutters(mask, gw, gh, bot, depth + 1, out);
            return;
        }
    }

    // Check vertical gutter lines inside box
    if (box.width() > gw * 0.42) {
        const int xStart = box.minX + std::max(4, box.width() / 7);
        const int xEnd = box.maxX - std::max(4, box.width() / 7);
        int bestRunX = -1;
        int bestRunLen = 0;
        int curRunStart = -1;
        int curRunLen = 0;
        const int maxAllowedInk = std::max(1, box.height() / 24);
        for (int x = xStart; x <= xEnd; ++x) {
            int ink = 0;
            for (int y = box.minY; y <= box.maxY; ++y)
                ink += mask[y * gw + x];
            if (ink <= maxAllowedInk) {
                if (curRunStart < 0) curRunStart = x;
                ++curRunLen;
                if (curRunLen > bestRunLen) {
                    bestRunLen = curRunLen;
                    bestRunX = curRunStart + curRunLen / 2;
                }
            } else {
                curRunStart = -1;
                curRunLen = 0;
            }
        }
        if (bestRunLen >= 2 && bestRunX > box.minX + 4 && bestRunX < box.maxX - 4) {
            RawPanelBox left = box;
            left.maxX = bestRunX - 1;
            RawPanelBox right = box;
            right.minX = bestRunX + 1;
            splitBoxByGutters(mask, gw, gh, left, depth + 1, out);
            splitBoxByGutters(mask, gw, gh, right, depth + 1, out);
            return;
        }
    }

    out.push_back(box);
}

} // namespace

// Fast ARM64 NEON-vectorizable single-channel extractor for already-grayscale manga pages (R == G == B).
// On little-endian ARM64, green is at byte offset +1 for RGB32/ARGB32/RGBA8888/RGBX8888 AND RGB888/BGR888!
QImage SmoothMangaCanvas::extractGrayscaleFast(const QImage &src) {
    if (src.isNull())
        return {};
    const auto fmt = src.format();
    if (fmt == QImage::Format_Grayscale8)
        return src;

    const int w = src.width();
    const int h = src.height();
    if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32 ||
        fmt == QImage::Format_ARGB32_Premultiplied || fmt == QImage::Format_RGBA8888 ||
        fmt == QImage::Format_RGBA8888_Premultiplied || fmt == QImage::Format_RGBX8888) {
        QImage out(w, h, QImage::Format_Grayscale8);
        if (out.isNull())
            return {};
        for (int y = 0; y < h; ++y) {
            const uchar * __restrict s = src.constScanLine(y);
            uchar * __restrict d = out.scanLine(y);
            for (int x = 0; x < w; ++x)
                d[x] = s[x * 4 + 1];
        }
        return out;
    }
    if (fmt == QImage::Format_RGB888 || fmt == QImage::Format_BGR888) {
        QImage out(w, h, QImage::Format_Grayscale8);
        if (out.isNull())
            return {};
        for (int y = 0; y < h; ++y) {
            const uchar * __restrict s = src.constScanLine(y);
            uchar * __restrict d = out.scanLine(y);
            for (int x = 0; x < w; ++x)
                d[x] = s[x * 3 + 1];
        }
        return out;
    }
    return src.convertToFormat(QImage::Format_Grayscale8);
}

DecodedMangaPage SmoothMangaCanvas::decodePageBytesOffThread(const QByteArray &bytes,
                                                             bool allowGrayscaleFastPath,
                                                             bool computeAutoCrop) {
    DecodedMangaPage res;
    if (bytes.isEmpty())
        return res;
    QElapsedTimer clk;
    clk.start();

    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf);
    reader.setAutoTransform(true);
    const QImage raw = reader.read();
    if (raw.isNull())
        return res;

    res.origWidth = raw.width();
    res.origHeight = raw.height();
    res.isGrayscale = isImageGrayscaleFast(raw);
    if (res.isGrayscale && allowGrayscaleFastPath) {
        res.image = extractGrayscaleFast(raw);
    } else {
        res.image = (raw.format() == QImage::Format_RGBA8888)
                        ? raw
                        : raw.convertToFormat(QImage::Format_RGBA8888);
    }
    if (res.image.isNull())
        return {};
    res.cropNorm = computeAutoCrop ? detectContentCropNormalized(res.image)
                                   : QRectF(0.0, 0.0, 1.0, 1.0);
    res.decodeMs = static_cast<double>(clk.nsecsElapsed()) * 1e-6;
    return res;
}

DecodedMangaPage SmoothMangaCanvas::decodePageFileOffThread(const QString &filePath,
                                                            bool allowGrayscaleFastPath,
                                                            bool computeAutoCrop) {
    DecodedMangaPage res;
    if (filePath.isEmpty())
        return res;
    QElapsedTimer clk;
    clk.start();

    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    const QImage raw = reader.read();
    if (raw.isNull())
        return res;

    res.origWidth = raw.width();
    res.origHeight = raw.height();
    res.isGrayscale = isImageGrayscaleFast(raw);
    if (res.isGrayscale && allowGrayscaleFastPath) {
        res.image = extractGrayscaleFast(raw);
    } else {
        res.image = (raw.format() == QImage::Format_RGBA8888)
                        ? raw
                        : raw.convertToFormat(QImage::Format_RGBA8888);
    }
    if (res.image.isNull())
        return {};
    res.cropNorm = computeAutoCrop ? detectContentCropNormalized(res.image)
                                   : QRectF(0.0, 0.0, 1.0, 1.0);
    res.decodeMs = static_cast<double>(clk.nsecsElapsed()) * 1e-6;
    return res;
}

bool SmoothMangaCanvas::isImageGrayscaleFast(const QImage &img) {
    if (img.isNull() || img.width() <= 0 || img.height() <= 0)
        return false;
    if (img.format() == QImage::Format_Grayscale8 || img.format() == QImage::Format_Grayscale16 ||
        img.format() == QImage::Format_Mono || img.format() == QImage::Format_MonoLSB) {
        return true;
    }
    // Fast strided 24x24 grid probe (~0.02 ms) — detects B&W manga with zero false positives on color webtoons
    const int w = img.width();
    const int h = img.height();
    const int stepX = std::max(1, w / 24);
    const int stepY = std::max(1, h / 24);
    int coloredSamples = 0;
    for (int y = stepY / 2; y < h; y += stepY) {
        for (int x = stepX / 2; x < w; x += stepX) {
            const QRgb px = img.pixel(x, y);
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            const int mx = std::max({r, g, b});
            const int mn = std::min({r, g, b});
            if (mx - mn > 14) {
                if (++coloredSamples >= 3)
                    return false;
            }
        }
    }
    return true;
}

QRectF SmoothMangaCanvas::detectContentCropNormalized(const QImage &img) {
    if (img.isNull() || img.width() < 64 || img.height() < 64)
        return QRectF(0.0, 0.0, 1.0, 1.0);

    const int w = img.width();
    const int h = img.height();
    const auto fmt = img.format();
    int bpp = 0;
    int gOff = 0;
    if (fmt == QImage::Format_Grayscale8) {
        bpp = 1;
        gOff = 0;
    } else if (fmt == QImage::Format_RGB888 || fmt == QImage::Format_BGR888) {
        bpp = 3;
        gOff = 1;
    } else if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32 ||
               fmt == QImage::Format_ARGB32_Premultiplied || fmt == QImage::Format_RGBA8888 ||
               fmt == QImage::Format_RGBA8888_Premultiplied || fmt == QImage::Format_RGBX8888) {
        bpp = 4;
        gOff = 1;
    }
    // Zero-allocation direct scanline luminance probe (falls back only for exotic formats)
    const QImage fallbackProbe = (bpp == 0) ? img.convertToFormat(QImage::Format_Grayscale8) : QImage();
    const QImage &src = (bpp == 0) ? fallbackProbe : img;
    if (bpp == 0) {
        if (src.isNull())
            return QRectF(0.0, 0.0, 1.0, 1.0);
        bpp = 1;
        gOff = 0;
    }

    // Determine whether border is predominantly white (>=232) or black (<=22) using 4 corners
    auto lumAt = [&](int x, int y) -> int {
        return static_cast<int>(src.constScanLine(y)[x * bpp + gOff]);
    };
    const int corners[4] = {
        lumAt(2, 2), lumAt(w - 3, 2), lumAt(2, h - 3), lumAt(w - 3, h - 3)
    };
    int whiteCorners = 0;
    int blackCorners = 0;
    for (int c : corners) {
        if (c >= 232) ++whiteCorners;
        if (c <= 22) ++blackCorners;
    }
    if (whiteCorners < 3 && blackCorners < 3)
        return QRectF(0.0, 0.0, 1.0, 1.0);

    const bool cropWhite = (whiteCorners >= 3);
    auto isMarginPx = [cropWhite](int v) -> bool {
        return cropWhite ? (v >= 232) : (v <= 22);
    };

    // Clamp max auto-crop strictly to 22% per edge so minimalist panels / full-bleed art are never over-cropped!
    const int maxCropX = static_cast<int>(w * 0.22);
    const int maxCropY = static_cast<int>(h * 0.18);
    const int strideY = std::max(1, h / 64);
    const int strideX = std::max(1, w / 48);

    auto colIsBlank = [&](int x) -> bool {
        int nonMargin = 0;
        const int off = x * bpp + gOff;
        for (int y = 0; y < h; y += strideY) {
            if (!isMarginPx(static_cast<int>(src.constScanLine(y)[off]))) {
                if (++nonMargin >= 2)
                    return false;
            }
        }
        return true;
    };
    auto rowIsBlank = [&](int y) -> bool {
        const uchar *line = src.constScanLine(y) + gOff;
        int nonMargin = 0;
        for (int x = 0; x < w; x += strideX) {
            if (!isMarginPx(static_cast<int>(line[x * bpp]))) {
                if (++nonMargin >= 2)
                    return false;
            }
        }
        return true;
    };

    int left = 0;
    while (left < maxCropX && colIsBlank(left))
        left += 2;
    int right = w - 1;
    while ((w - 1 - right) < maxCropX && colIsBlank(right))
        right -= 2;
    int top = 0;
    while (top < maxCropY && rowIsBlank(top))
        top += 2;
    int bottom = h - 1;
    while ((h - 1 - bottom) < maxCropY && rowIsBlank(bottom))
        bottom -= 2;

    // Leave a tiny 4px breathing gutter so panel outlines never touch screen bezel
    left = std::max(0, left - 4);
    right = std::min(w - 1, right + 4);
    top = std::max(0, top - 4);
    bottom = std::min(h - 1, bottom + 4);

    if (right - left < w * 0.54 || bottom - top < h * 0.58)
        return QRectF(0.0, 0.0, 1.0, 1.0);

    const double nx = static_cast<double>(left) / static_cast<double>(w);
    const double ny = static_cast<double>(top) / static_cast<double>(h);
    const double nw = static_cast<double>(right - left + 1) / static_cast<double>(w);
    const double nh = static_cast<double>(bottom - top + 1) / static_cast<double>(h);
    // Ignore trivial <2% margins
    if (nw > 0.98 && nh > 0.98)
        return QRectF(0.0, 0.0, 1.0, 1.0);
    return QRectF(nx, ny, nw, nh);
}

QVector<QRectF> SmoothMangaCanvas::detectMangaPanels(const QImage &img, ReadingDirection dir) {
    if (img.isNull() || img.width() < 48 || img.height() < 48)
        return {QRectF(0.0, 0.0, 1.0, 1.0)};

    const int srcW = img.width();
    const int srcH = img.height();
    const auto fmt = img.format();
    int bpp = 0;
    int gOff = 0;
    if (fmt == QImage::Format_Grayscale8) {
        bpp = 1;
        gOff = 0;
    } else if (fmt == QImage::Format_RGB888 || fmt == QImage::Format_BGR888) {
        bpp = 3;
        gOff = 1;
    } else if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32 ||
               fmt == QImage::Format_ARGB32_Premultiplied || fmt == QImage::Format_RGBA8888 ||
               fmt == QImage::Format_RGBA8888_Premultiplied || fmt == QImage::Format_RGBX8888) {
        bpp = 4;
        gOff = 1;
    }
    const QImage fallbackGray = (bpp == 0) ? img.convertToFormat(QImage::Format_Grayscale8) : QImage();
    const QImage &src = (bpp == 0) ? fallbackGray : img;
    if (bpp == 0) {
        if (src.isNull())
            return {QRectF(0.0, 0.0, 1.0, 1.0)};
        bpp = 1;
        gOff = 0;
    }

    // 1. Fast direct-scanline downsample to ~180x270 (<0.2 ms on Cortex-A73/A53)
    constexpr int gw = 180;
    const int gh = std::clamp(static_cast<int>(std::lround(static_cast<double>(gw) * srcH / std::max(1, srcW))), 100, 270);
    std::vector<uint8_t> lum(static_cast<size_t>(gw * gh));
    for (int y = 0; y < gh; ++y) {
        const int sy = std::min(srcH - 1, (y * srcH) / gh);
        const uchar *line = src.constScanLine(sy) + gOff;
        uint8_t *dst = lum.data() + y * gw;
        for (int x = 0; x < gw; ++x) {
            const int sx = std::min(srcW - 1, (x * srcW) / gw);
            dst[x] = line[sx * bpp];
        }
    }

    // 2. Estimate gutter luminance from inset perimeter (2% inset avoids thin border artifacts)
    std::vector<uint8_t> borderSamples;
    borderSamples.reserve(static_cast<size_t>((gw + gh) * 2));
    const int insX = std::max(1, gw / 45);
    const int insY = std::max(1, gh / 45);
    for (int x = 0; x < gw; ++x) {
        borderSamples.push_back(lum[static_cast<size_t>(insY * gw + x)]);
        borderSamples.push_back(lum[static_cast<size_t>((gh - 1 - insY) * gw + x)]);
    }
    for (int y = 0; y < gh; ++y) {
        borderSamples.push_back(lum[static_cast<size_t>(y * gw + insX)]);
        borderSamples.push_back(lum[static_cast<size_t>(y * gw + (gw - 1 - insX))]);
    }
    std::nth_element(borderSamples.begin(),
                     borderSamples.begin() + static_cast<ptrdiff_t>(borderSamples.size() / 2),
                     borderSamples.end());
    const int gutterLum = static_cast<int>(borderSamples[borderSamples.size() / 2]);

    // 3. Binary content mask + full-span gutter projection strengthening
    std::vector<uint8_t> mask(static_cast<size_t>(gw * gh), 0);
    constexpr int kGutterTol = 12;
    for (int i = 0; i < gw * gh; ++i) {
        if (std::abs(static_cast<int>(lum[static_cast<size_t>(i)]) - gutterLum) > kGutterTol)
            mask[static_cast<size_t>(i)] = 1;
    }

    // Clear near-empty full-span rows/cols (>=96% gutter) to break 1px noise bridges
    const int rowMaxInk = std::max(1, gw / 25);
    for (int y = 0; y < gh; ++y) {
        int ink = 0;
        uint8_t *row = mask.data() + y * gw;
        for (int x = 0; x < gw; ++x)
            ink += row[x];
        if (ink <= rowMaxInk)
            std::memset(row, 0, static_cast<size_t>(gw));
    }
    const int colMaxInk = std::max(1, gh / 25);
    for (int x = 0; x < gw; ++x) {
        int ink = 0;
        for (int y = 0; y < gh; ++y)
            ink += mask[static_cast<size_t>(y * gw + x)];
        if (ink <= colMaxInk) {
            for (int y = 0; y < gh; ++y)
                mask[static_cast<size_t>(y * gw + x)] = 0;
        }
    }

    // 4. Connected-component bounding boxes (division-free 4-connected flat-queue BFS)
    std::vector<uint8_t> visited(static_cast<size_t>(gw * gh), 0);
    std::vector<uint32_t> queue;
    queue.reserve(static_cast<size_t>(gw * gh));
    std::vector<RawPanelBox> rawBoxes;

    const int minW = std::max(10, static_cast<int>(gw * 0.09));
    const int minH = std::max(10, static_cast<int>(gh * 0.06));
    const int minArea = std::max(120, static_cast<int>(gw * gh * 0.015));

    const uint8_t *maskData = mask.data();
    uint8_t *visData = visited.data();
    for (int y = 0; y < gh; ++y) {
        const int rowOff = y * gw;
        for (int x = 0; x < gw; ++x) {
            const int startIdx = rowOff + x;
            if (!maskData[startIdx] || visData[startIdx])
                continue;
            visData[startIdx] = 1;
            queue.clear();
            queue.push_back((static_cast<uint32_t>(y) << 16) | static_cast<uint32_t>(x));
            int minX = x, maxX = x, minY = y, maxY = y;
            size_t head = 0;
            while (head < queue.size()) {
                const uint32_t packed = queue[head++];
                const int cx = static_cast<int>(packed & 0xFFFFu);
                const int cy = static_cast<int>(packed >> 16);
                const int idx = cy * gw + cx;
                if (cx < minX) minX = cx;
                if (cx > maxX) maxX = cx;
                if (cy < minY) minY = cy;
                if (cy > maxY) maxY = cy;

                if (cx > 0) {
                    const int n = idx - 1;
                    if (maskData[n] && !visData[n]) {
                        visData[n] = 1;
                        queue.push_back((static_cast<uint32_t>(cy) << 16) | static_cast<uint32_t>(cx - 1));
                    }
                }
                if (cx + 1 < gw) {
                    const int n = idx + 1;
                    if (maskData[n] && !visData[n]) {
                        visData[n] = 1;
                        queue.push_back((static_cast<uint32_t>(cy) << 16) | static_cast<uint32_t>(cx + 1));
                    }
                }
                if (cy > 0) {
                    const int n = idx - gw;
                    if (maskData[n] && !visData[n]) {
                        visData[n] = 1;
                        queue.push_back((static_cast<uint32_t>(cy - 1) << 16) | static_cast<uint32_t>(cx));
                    }
                }
                if (cy + 1 < gh) {
                    const int n = idx + gw;
                    if (maskData[n] && !visData[n]) {
                        visData[n] = 1;
                        queue.push_back((static_cast<uint32_t>(cy + 1) << 16) | static_cast<uint32_t>(cx));
                    }
                }
            }
            RawPanelBox b{minX, minY, maxX, maxY};
            if (b.width() >= minW && b.height() >= minH && b.area() >= minArea)
                rawBoxes.push_back(b);
        }
    }

    // 5. Split any accidentally bridged giant boxes along clean interior gutters
    std::vector<RawPanelBox> splitBoxes;
    splitBoxes.reserve(rawBoxes.size() + 4);
    for (const auto &b : rawBoxes)
        splitBoxByGutters(mask, gw, gh, b, 0, splitBoxes);

    // 6. Absorb sub-components nested inside larger framed panels (>62% overlap)
    std::sort(splitBoxes.begin(), splitBoxes.end(),
              [](const RawPanelBox &a, const RawPanelBox &b) { return a.area() > b.area(); });
    std::vector<RawPanelBox> merged;
    for (const auto &b : splitBoxes) {
        if (b.width() < minW || b.height() < minH || b.area() < minArea)
            continue;
        bool absorbed = false;
        for (auto &keep : merged) {
            const int ix0 = std::max(keep.minX, b.minX);
            const int iy0 = std::max(keep.minY, b.minY);
            const int ix1 = std::min(keep.maxX, b.maxX);
            const int iy1 = std::min(keep.maxY, b.maxY);
            if (ix1 >= ix0 && iy1 >= iy0) {
                const int inter = (ix1 - ix0 + 1) * (iy1 - iy0 + 1);
                if (inter >= static_cast<int>(b.area() * 0.62)) {
                    keep.minX = std::min(keep.minX, b.minX);
                    keep.minY = std::min(keep.minY, b.minY);
                    keep.maxX = std::max(keep.maxX, b.maxX);
                    keep.maxY = std::max(keep.maxY, b.maxY);
                    absorbed = true;
                    break;
                }
            }
        }
        if (!absorbed)
            merged.push_back(b);
    }

    if (merged.empty())
        return {detectContentCropNormalized(img)};

    // 7. Sort in authentic manga/comic reading order (row-banded top-to-bottom, RTL or LTR within band)
    std::sort(merged.begin(), merged.end(),
              [](const RawPanelBox &a, const RawPanelBox &b) { return a.minY < b.minY; });

    struct RowBand {
        int topY = 0;
        int botY = 0;
        std::vector<RawPanelBox> items;
    };
    std::vector<RowBand> bands;
    for (const auto &b : merged) {
        bool placed = false;
        for (auto &band : bands) {
            const int ovTop = std::max(band.topY, b.minY);
            const int ovBot = std::min(band.botY, b.maxY);
            const int ovH = std::max(0, ovBot - ovTop + 1);
            const int minBandH = std::min(band.botY - band.topY + 1, b.height());
            if (ovH >= static_cast<int>(minBandH * 0.35)) {
                band.items.push_back(b);
                band.topY = std::min(band.topY, b.minY);
                band.botY = std::max(band.botY, b.maxY);
                placed = true;
                break;
            }
        }
        if (!placed)
            bands.push_back(RowBand{b.minY, b.maxY, {b}});
    }

    std::sort(bands.begin(), bands.end(),
              [](const RowBand &a, const RowBand &b) { return a.topY < b.topY; });

    QVector<QRectF> panels;
    panels.reserve(static_cast<int>(merged.size()));
    const double padX = 0.015;
    const double padY = 0.012;
    for (auto &band : bands) {
        std::sort(band.items.begin(), band.items.end(), [dir](const RawPanelBox &a, const RawPanelBox &b) {
            const double ca = 0.5 * (a.minX + a.maxX);
            const double cb = 0.5 * (b.minX + b.maxX);
            return (dir == ReadingDirection::Rtl) ? (ca > cb) : (ca < cb);
        });
        for (const auto &b : band.items) {
            const double x0 = std::max(0.0, static_cast<double>(b.minX) / gw - padX);
            const double y0 = std::max(0.0, static_cast<double>(b.minY) / gh - padY);
            const double x1 = std::min(1.0, static_cast<double>(b.maxX + 1) / gw + padX);
            const double y1 = std::min(1.0, static_cast<double>(b.maxY + 1) / gh + padY);
            if (x1 - x0 > 0.05 && y1 - y0 > 0.04)
                panels.append(QRectF(x0, y0, x1 - x0, y1 - y0));
        }
    }

    if (panels.isEmpty())
        panels.append(detectContentCropNormalized(img));
    return panels;
}

SmoothMangaCanvas::SmoothMangaCanvas(QWidget *parent)
    : QOpenGLWidget(parent) {
    QSurfaceFormat fmt = format();
    fmt.setAlphaBufferSize(0); // Opaque surface -> KWin Wayland lower-overhead compositing / direct scanout!
    fmt.setSwapInterval(1);    // Lock strictly to DSI-1 60.00 Hz Wayland vsync!
    setFormat(fmt);

    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::ClickFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    connect(this, &QOpenGLWidget::frameSwapped, this, &SmoothMangaCanvas::onFrameSwapped);

    m_fallbackTick = new QTimer(this);
    m_fallbackTick->setTimerType(Qt::PreciseTimer);
    m_fallbackTick->setInterval(16);
    connect(m_fallbackTick, &QTimer::timeout, this, [this]() {
        if (!hasActiveScrollDriver() && std::fabs(m_velX) < 4.0 && std::fabs(m_velY) < 4.0) {
            m_velX = 0.0;
            m_velY = 0.0;
            m_animating = false;
            m_fallbackTick->stop();
            return;
        }
        if (!m_glReady || !isVisible() || (m_frameClock.isValid() && m_frameClock.elapsed() >= 48)) {
            stepScrollPhysics();
            update();
        }
    });
}

SmoothMangaCanvas::~SmoothMangaCanvas() {
    if (m_glReady && context()) {
        makeCurrent();
        clearAllGpuTextures();
        if (m_supportsGles3 && m_pboRing[0] != 0) {
            glDeleteBuffers(kPboRingSize, m_pboRing);
            for (int i = 0; i < kPboRingSize; ++i)
                m_pboRing[i] = 0;
        }
        doneCurrent();
    }
}

void SmoothMangaCanvas::setCanvasBackground(const QColor &color) {
    if (m_bgColor == color)
        return;
    m_bgColor = color;
    QVector<int> msgKeys;
    for (auto it = m_gpuPages.cbegin(); it != m_gpuPages.cend(); ++it) {
        if (it.value().isMessage)
            msgKeys.append(it.key());
    }
    for (int k : msgKeys)
        deleteGpuPage(k);
    update();
}

void SmoothMangaCanvas::setReadingDirection(ReadingDirection dir) {
    if (m_direction == dir)
        return;
    m_direction = dir;
    m_pagePanels.clear();
    if (m_viewMode == MangaViewMode::PanelFlow)
        syncPanelTargetForCurrentPage(false);
    update();
}

void SmoothMangaCanvas::setAutoCropMargins(bool enabled) {
    if (m_autoCropMargins == enabled)
        return;
    m_autoCropMargins = enabled;
    if (enabled) {
        for (auto it = m_pageImages.cbegin(); it != m_pageImages.cend(); ++it) {
            if (!m_pageCropNorm.contains(it.key()) || m_pageCropNorm.value(it.key()) == QRectF(0.0, 0.0, 1.0, 1.0))
                m_pageCropNorm.insert(it.key(), detectContentCropNormalized(it.value()));
        }
    }
    recomputeLayout(m_viewMode == MangaViewMode::ContinuousScroll, pageIndexAtViewportCenter());
    update();
}

void SmoothMangaCanvas::setAntiMoireFilter(bool enabled) {
    if (m_antiMoireFilter == enabled)
        return;
    m_antiMoireFilter = enabled;
    if (m_glReady && context() && m_supportsGles3) {
        const bool alreadyCur = (QOpenGLContext::currentContext() == context());
        if (!alreadyCur)
            makeCurrent();
        for (auto it = m_gpuPages.begin(); it != m_gpuPages.end(); ++it) {
            if (it.value().isMessage)
                continue;
            for (const auto &sl : it.value().slices) {
                if (sl.texId == 0)
                    continue;
                glBindTexture(GL_TEXTURE_2D, sl.texId);
                if (enabled && !it.value().hasMipmaps)
                    glGenerateMipmap(GL_TEXTURE_2D);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                (enabled && (it.value().hasMipmaps || m_supportsGles3))
                                    ? GL_LINEAR_MIPMAP_LINEAR
                                    : GL_LINEAR);
            }
            if (enabled)
                it.value().hasMipmaps = true;
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        if (!alreadyCur)
            doneCurrent();
    }
    update();
}

void SmoothMangaCanvas::setPboUploadEnabled(bool enabled) {
    m_pboUploadEnabled = enabled;
}

void SmoothMangaCanvas::setWarmthPreset(MangaWarmthPreset preset) {
    if (m_warmthPreset == preset)
        return;
    m_warmthPreset = preset;
    update();
}

void SmoothMangaCanvas::setCrispInkBoost(bool enabled) {
    if (m_crispInkBoost == enabled)
        return;
    m_crispInkBoost = enabled;
    update();
}

void SmoothMangaCanvas::setSmartSpreadSplit(bool enabled) {
    if (m_smartSpreadSplit == enabled)
        return;
    m_smartSpreadSplit = enabled;
    m_spreadHalf = 0;
    recomputeLayout(false, -1);
    update();
}

void SmoothMangaCanvas::setGrayscaleFastPath(bool enabled) {
    if (m_grayscaleFastPath == enabled)
        return;
    m_grayscaleFastPath = enabled;
    clearAllGpuTextures();
    update();
}

bool SmoothMangaCanvas::isPageSpread(int pageIndex) const {
    if (!m_smartSpreadSplit || m_viewMode == MangaViewMode::ContinuousScroll || m_viewMode == MangaViewMode::PanelFlow)
        return false;
    const auto it = m_pageImages.constFind(pageIndex);
    if (it == m_pageImages.cend() || it.value().width() <= 0 || it.value().height() <= 0)
        return false;
    const QRectF crop = m_autoCropMargins ? m_pageCropNorm.value(pageIndex, QRectF(0, 0, 1, 1))
                                          : QRectF(0, 0, 1, 1);
    const double effW = static_cast<double>(it.value().width()) * crop.width();
    const double effH = static_cast<double>(it.value().height()) * crop.height();
    return effW > effH * 1.15;
}

bool SmoothMangaCanvas::isActivePageSpread() const {
    return isPageSpread(m_singlePageIdx);
}

bool SmoothMangaCanvas::stepSpreadHalf(int logicalDelta) {
    if (!isActivePageSpread())
        return false;
    if (logicalDelta > 0 && m_spreadHalf == 0) {
        m_spreadHalf = 1;
        m_scrollX = 0.0;
        m_scrollY = 0.0;
        update();
        return true;
    }
    if (logicalDelta < 0 && m_spreadHalf == 1) {
        m_spreadHalf = 0;
        m_scrollX = 0.0;
        m_scrollY = 0.0;
        update();
        return true;
    }
    return false;
}

QVector<QRectF> SmoothMangaCanvas::panelsForPage(int pageIndex) {
    auto cached = m_pagePanels.constFind(pageIndex);
    if (cached != m_pagePanels.cend())
        return cached.value();
    const auto imgIt = m_pageImages.constFind(pageIndex);
    if (imgIt == m_pageImages.cend() || imgIt.value().isNull())
        return {QRectF(0.0, 0.0, 1.0, 1.0)};
    const QVector<QRectF> panels = detectMangaPanels(imgIt.value(), m_direction);
    m_pagePanels.insert(pageIndex, panels);
    return panels;
}

int SmoothMangaCanvas::currentPagePanelCount() {
    return panelsForPage(m_singlePageIdx).size();
}

void SmoothMangaCanvas::syncPanelTargetForCurrentPage(bool animate) {
    const QVector<QRectF> panels = panelsForPage(m_singlePageIdx);
    const int count = std::max(1, static_cast<int>(panels.size()));
    if (m_pendingStartAtLastPanel) {
        m_currentPanelIdx = count - 1;
        m_pendingStartAtLastPanel = false;
    } else {
        m_currentPanelIdx = std::clamp(m_currentPanelIdx, 0, count - 1);
    }
    const QRectF target = panels.isEmpty() ? QRectF(0.0, 0.0, 1.0, 1.0) : panels.at(m_currentPanelIdx);
    if (animate && m_panelCurrUv.width() > 0.01 && m_panelCurrUv.height() > 0.01) {
        m_panelStartUv = m_panelCurrUv;
        m_panelTargetUv = target;
        m_panelAnimSec = 0.0;
        m_panelAnimating = true;
        ensureAnimationRunning();
    } else {
        m_panelCurrUv = target;
        m_panelStartUv = target;
        m_panelTargetUv = target;
        m_panelAnimating = false;
        m_panelAnimSec = 0.0;
        recomputeLayout(false, -1);
        update();
    }
    Q_EMIT panelStateChanged(m_singlePageIdx, m_currentPanelIdx, count);
}

void SmoothMangaCanvas::setCurrentPanel(int panelIdx, bool animate) {
    const QVector<QRectF> panels = panelsForPage(m_singlePageIdx);
    const int count = std::max(1, static_cast<int>(panels.size()));
    m_currentPanelIdx = std::clamp(panelIdx, 0, count - 1);
    m_pendingStartAtLastPanel = false;
    syncPanelTargetForCurrentPage(animate);
}

bool SmoothMangaCanvas::stepPanel(int logicalDelta) {
    if (m_viewMode != MangaViewMode::PanelFlow)
        return false;
    const QVector<QRectF> panels = panelsForPage(m_singlePageIdx);
    if (panels.size() <= 1)
        return false;
    const int next = m_currentPanelIdx + ((logicalDelta >= 0) ? 1 : -1);
    if (next < 0 || next >= panels.size())
        return false;
    setCurrentPanel(next, true);
    return true;
}

void SmoothMangaCanvas::focusNormalizedPoint(const QPointF &normPt, int panelIdx) {
    const double nx = std::clamp(normPt.x(), 0.0, 1.0);
    const double ny = std::clamp(normPt.y(), 0.0, 1.0);
    if (m_viewMode == MangaViewMode::PanelFlow) {
        if (panelIdx >= 0) {
            setCurrentPanel(panelIdx, true);
            return;
        }
        const QVector<QRectF> panels = panelsForPage(m_singlePageIdx);
        for (int i = 0; i < panels.size(); ++i) {
            if (panels[i].contains(QPointF(nx, ny))) {
                setCurrentPanel(i, true);
                return;
            }
        }
        // Center a smooth 50% zoom box around tapped point if outside detected panel
        const double bw = 0.55;
        const double bh = 0.45;
        const double rx = std::clamp(nx - bw * 0.5, 0.0, 1.0 - bw);
        const double ry = std::clamp(ny - bh * 0.5, 0.0, 1.0 - bh);
        m_panelStartUv = m_panelCurrUv;
        m_panelTargetUv = QRectF(rx, ry, bw, bh);
        m_panelAnimSec = 0.0;
        m_panelAnimating = true;
        ensureAnimationRunning();
        return;
    }

    const int pageIdx = (m_viewMode == MangaViewMode::ContinuousScroll) ? pageIndexAtViewportCenter() : m_singlePageIdx;
    const int slotIdx = (m_viewMode == MangaViewMode::ContinuousScroll) ? pageIdx : 0;
    if (slotIdx >= 0 && slotIdx < m_slots.size()) {
        const auto &slot = m_slots[slotIdx];
        const double targetX = nx * slot.width - static_cast<double>(width()) * 0.5;
        const double targetY = slot.topY + ny * slot.height - static_cast<double>(height()) * 0.5;
        setScrollPos(targetX, targetY, true);
    }
}

QRectF SmoothMangaCanvas::effectiveUvRectForPage(int pageIndex) const {
    if (m_viewMode == MangaViewMode::PanelFlow && pageIndex == m_singlePageIdx) {
        if (m_panelCurrUv.width() > 0.01 && m_panelCurrUv.height() > 0.01)
            return m_panelCurrUv;
    }
    QRectF r = m_autoCropMargins ? m_pageCropNorm.value(pageIndex, QRectF(0.0, 0.0, 1.0, 1.0))
                                 : QRectF(0.0, 0.0, 1.0, 1.0);
    if (m_viewMode != MangaViewMode::ContinuousScroll && isPageSpread(pageIndex)) {
        // RTL manga: Half 0 = right page, Half 1 = left page. LTR comic: Half 0 = left, Half 1 = right.
        const bool showRightHalf = (m_direction == ReadingDirection::Rtl) ? (m_spreadHalf == 0) : (m_spreadHalf == 1);
        const double halfW = r.width() * 0.5;
        r = QRectF(showRightHalf ? (r.left() + halfW) : r.left(), r.top(), halfW, r.height());
    }
    return r;
}

void SmoothMangaCanvas::setChapterLayout(int pageCount, MangaViewMode mode, int zoomPercent, int currentPage) {
    const int newCount = std::max(0, pageCount);
    const int newZoom = std::clamp(zoomPercent, 100, 175);
    const int newSingle = std::clamp(currentPage, 0, std::max(0, newCount - 1));
    const bool modeChanged = (m_viewMode != mode);
    const bool zoomChanged = (m_zoomPercent != newZoom);
    const bool countChanged = (m_pageCount != newCount);

    m_pageCount = newCount;
    m_viewMode = mode;
    m_zoomPercent = newZoom;
    m_singlePageIdx = newSingle;
    if (modeChanged) {
        m_spreadHalf = 0;
        m_currentPanelIdx = 0;
        m_pendingStartAtLastPanel = false;
        m_panelAnimating = false;
    }

    if (m_viewMode == MangaViewMode::PanelFlow) {
        syncPanelTargetForCurrentPage(false);
    }
    if (modeChanged || zoomChanged || countChanged) {
        recomputeLayout(zoomChanged && !modeChanged && m_viewMode == MangaViewMode::ContinuousScroll, newSingle);
    }
    update();
}

void SmoothMangaCanvas::setPageImage(int pageIndex, const QPixmap &pixmap) {
    if (pageIndex < 0 || pixmap.isNull())
        return;
    setPageImageRaw(pageIndex, pixmap.toImage());
}

void SmoothMangaCanvas::setPageImageRaw(int pageIndex, const QImage &image) {
    if (pageIndex < 0 || image.isNull())
        return;

    DecodedMangaPage decoded;
    decoded.origWidth = image.width();
    decoded.origHeight = image.height();
    decoded.isGrayscale = isImageGrayscaleFast(image);
    decoded.image = (decoded.isGrayscale && m_grayscaleFastPath)
                        ? extractGrayscaleFast(image)
                        : ((image.format() == QImage::Format_RGBA8888)
                               ? image
                               : image.convertToFormat(QImage::Format_RGBA8888));
    if (decoded.image.isNull())
        return;
    decoded.cropNorm = m_autoCropMargins ? detectContentCropNormalized(decoded.image)
                                         : QRectF(0.0, 0.0, 1.0, 1.0);
    setPageDecoded(pageIndex, decoded);
}

void SmoothMangaCanvas::setPageDecoded(int pageIndex, const DecodedMangaPage &decoded) {
    if (pageIndex < 0 || !decoded.isValid())
        return;

    const bool isGray = decoded.isGrayscale;
    QImage stored = decoded.image;
    if (isGray && m_grayscaleFastPath && stored.format() != QImage::Format_Grayscale8)
        stored = extractGrayscaleFast(stored);
    else if ((!isGray || !m_grayscaleFastPath) && stored.format() != QImage::Format_RGBA8888)
        stored = stored.convertToFormat(QImage::Format_RGBA8888);
    if (stored.isNull())
        return;

    const QRectF crop = m_autoCropMargins ? decoded.cropNorm : QRectF(0.0, 0.0, 1.0, 1.0);
    const double areaGainPct = (crop.width() * crop.height() > 0.05)
                                   ? ((1.0 / (crop.width() * crop.height())) - 1.0) * 100.0
                                   : 0.0;
    m_perfCropGainSum += std::max(0.0, areaGainPct);
    ++m_perfCropCount;

    const double oldSlotH = (pageIndex < m_slots.size()) ? m_slots[pageIndex].height : 0.0;
    const int anchorPage = pageIndexAtViewportCenter();

    m_pageMessages.remove(pageIndex);
    m_pageImages.insert(pageIndex, stored);
    m_pageCropNorm.insert(pageIndex, crop);
    m_pagePanels.remove(pageIndex);
    m_pageIsGray.insert(pageIndex, isGray);
    deleteGpuPage(pageIndex);

    for (auto it = m_pageImages.begin(); it != m_pageImages.end();) {
        if (std::abs(it.key() - anchorPage) > 14) {
            const int k = it.key();
            it = m_pageImages.erase(it);
            m_pageCropNorm.remove(k);
            m_pagePanels.remove(k);
            m_pageIsGray.remove(k);
            deleteGpuPage(k);
        } else {
            ++it;
        }
    }

    if (m_viewMode == MangaViewMode::PanelFlow && pageIndex == m_singlePageIdx) {
        syncPanelTargetForCurrentPage(false);
    }

    recomputeLayout(false, -1);

    if (m_viewMode == MangaViewMode::ContinuousScroll &&
        pageIndex < anchorPage && pageIndex < m_slots.size() && oldSlotH > 0.0) {
        const double diff = m_slots[pageIndex].height - oldSlotH;
        if (std::fabs(diff) >= 0.5)
            m_scrollY = std::clamp(m_scrollY + diff, 0.0, maxScrollY());
    }
    update();
}

void SmoothMangaCanvas::setPageMessage(int pageIndex, const QString &message) {
    if (pageIndex < 0)
        return;
    m_pageMessages.insert(pageIndex, message);
    deleteGpuPage(pageIndex);
    update();
}

void SmoothMangaCanvas::setCurrentSinglePage(int pageIndex, bool startAtLastPanel) {
    const int clamped = std::clamp(pageIndex, 0, std::max(0, m_pageCount - 1));
    m_singlePageIdx = clamped;
    m_spreadHalf = 0;
    m_currentPanelIdx = 0;
    m_pendingStartAtLastPanel = startAtLastPanel;
    if (m_viewMode == MangaViewMode::PanelFlow) {
        syncPanelTargetForCurrentPage(false);
        m_scrollX = 0.0;
        m_scrollY = 0.0;
        update();
    } else if (m_viewMode != MangaViewMode::ContinuousScroll) {
        recomputeLayout(false, -1);
        m_scrollX = 0.0;
        m_scrollY = 0.0;
        update();
    }
}

void SmoothMangaCanvas::clearAllPages() {
    stopMotion();
    m_pageImages.clear();
    m_pageCropNorm.clear();
    m_pagePanels.clear();
    m_pageIsGray.clear();
    m_pageMessages.clear();
    m_slots.clear();
    m_pageCount = 0;
    m_singlePageIdx = 0;
    m_spreadHalf = 0;
    m_currentPanelIdx = 0;
    m_pendingStartAtLastPanel = false;
    m_panelCurrUv = QRectF(0.0, 0.0, 1.0, 1.0);
    m_panelStartUv = m_panelCurrUv;
    m_panelTargetUv = m_panelCurrUv;
    m_panelAnimating = false;
    m_totalWidth = 0.0;
    m_totalHeight = 0.0;
    m_scrollX = 0.0;
    m_scrollY = 0.0;
    clearAllGpuTextures();
    update();
}

int SmoothMangaCanvas::renderedSlotCount() const {
    if (m_pageCount <= 0)
        return 0;
    return (m_viewMode == MangaViewMode::ContinuousScroll) ? m_pageCount : 1;
}

double SmoothMangaCanvas::maxScrollX() const {
    return std::max(0.0, m_totalWidth - static_cast<double>(std::max(1, width())));
}

double SmoothMangaCanvas::maxScrollY() const {
    return std::max(0.0, m_totalHeight - static_cast<double>(std::max(1, height())));
}

void SmoothMangaCanvas::setScrollPos(double x, double y, bool emitSignal) {
    const double nx = std::clamp(x, 0.0, maxScrollX());
    const double ny = std::clamp(y, 0.0, maxScrollY());
    if (std::fabs(nx - m_scrollX) < 0.01 && std::fabs(ny - m_scrollY) < 0.01)
        return;
    m_scrollX = nx;
    m_scrollY = ny;
    update();
    if (emitSignal)
        Q_EMIT scrolled(m_scrollX, m_scrollY);
}

void SmoothMangaCanvas::scrollByPixels(double dx, double dy) {
    const double maxY = maxScrollY();
    const double beforeY = m_scrollY;
    setScrollPos(m_scrollX + dx, m_scrollY + dy, true);

    if (m_viewMode == MangaViewMode::ContinuousScroll && std::fabs(dy) > 0.1) {
        if (dy > 0.0 && maxY > 0.5 && beforeY >= maxY - 4.0) {
            m_edgeOverscrollAccum += dy;
            if (m_edgeOverscrollAccum >= 48.0) {
                m_edgeOverscrollAccum = 0.0;
                Q_EMIT overscrollEdge(+1);
            }
        } else if (dy < 0.0 && beforeY <= 4.0) {
            m_edgeOverscrollAccum += dy;
            if (m_edgeOverscrollAccum <= -48.0) {
                m_edgeOverscrollAccum = 0.0;
                Q_EMIT overscrollEdge(-1);
            }
        } else {
            m_edgeOverscrollAccum = 0.0;
        }
    }
}

void SmoothMangaCanvas::scrollByTrackpadDelta(double dy) {
    if (std::fabs(dy) < 0.01)
        return;
    // Direct trackpad drag overrides any previous kinetic fling velocity cleanly
    m_velX = 0.0;
    m_velY = 0.0;
    m_trackpadFlingActive = false;
    if (m_autoScrollEnabled && dy < 0.0)
        setAutoScrollEnabled(false);
    scrollByPixels(0.0, dy);
}

void SmoothMangaCanvas::applyScrollFling(double velPxPerSec) {
    if (m_viewMode != MangaViewMode::ContinuousScroll && maxScrollY() <= 2.0)
        return;
    if (std::fabs(velPxPerSec) < 25.0) {
        m_velY = 0.0;
        m_trackpadFlingActive = false;
        return;
    }
    if (m_autoScrollEnabled && velPxPerSec < 0.0)
        setAutoScrollEnabled(false);
    m_velY = std::clamp(velPxPerSec, -4200.0, 4200.0);
    m_trackpadFlingActive = true;
    ensureAnimationRunning();
}

void SmoothMangaCanvas::scrollToPage(int pageIndex) {
    if (m_viewMode != MangaViewMode::ContinuousScroll) {
        setCurrentSinglePage(pageIndex);
        return;
    }
    if (pageIndex < 0 || pageIndex >= m_slots.size())
        return;
    m_scrollY = std::clamp(m_slots[pageIndex].topY, 0.0, maxScrollY());
    m_edgeOverscrollAccum = 0.0;
    update();
}

void SmoothMangaCanvas::scrollToBottom() {
    m_scrollY = maxScrollY();
    m_edgeOverscrollAccum = 0.0;
    update();
}

int SmoothMangaCanvas::pageIndexAtViewportCenter() const {
    if (m_pageCount <= 0)
        return 0;
    if (m_viewMode != MangaViewMode::ContinuousScroll)
        return std::clamp(m_singlePageIdx, 0, m_pageCount - 1);
    if (m_slots.isEmpty())
        return 0;
    const double midY = m_scrollY + static_cast<double>(std::max(1, height())) * 0.45;
    for (int i = 0; i < m_slots.size(); ++i) {
        const auto &s = m_slots.at(i);
        if (midY >= s.topY && midY <= s.topY + s.height + kPageGapLogical)
            return i;
    }
    return (midY > m_totalHeight * 0.5) ? (m_slots.size() - 1) : 0;
}

void SmoothMangaCanvas::setScrollConfig(int speed1To10, int accel0To100) {
    m_scrollSpeed = std::clamp(speed1To10, 1, 10);
    m_accelPct = std::clamp(accel0To100, 0, 100);
}

void SmoothMangaCanvas::setTrackpadAccel(int accel0To100) {
    m_trackpadAccel = std::clamp(accel0To100, 0, 100);
}

void SmoothMangaCanvas::setDpadDirection(int dirY) {
    const int clamped = (dirY < 0) ? -1 : (dirY > 0 ? 1 : 0);
    if (clamped == m_dpadDirY)
        return;
    if (clamped != 0) {
        if ((clamped > 0 && m_dpadDirY <= 0) || (clamped < 0 && m_dpadDirY >= 0))
            m_dpadHoldSec = 0.0;
        if (clamped < 0 && m_autoScrollEnabled)
            setAutoScrollEnabled(false);
    }
    m_dpadDirY = clamped;
    if (m_dpadDirY != 0)
        ensureAnimationRunning();
}

void SmoothMangaCanvas::setStickAxes(double axisX, double axisY) {
    m_stickX = std::clamp(axisX, -1.0, 1.0);
    m_stickY = std::clamp(axisY, -1.0, 1.0);
    if (std::fabs(m_stickX) >= 0.16 || std::fabs(m_stickY) >= 0.16)
        ensureAnimationRunning();
}

void SmoothMangaCanvas::setAutoScrollEnabled(bool enabled) {
    if (m_autoScrollEnabled == enabled)
        return;
    m_autoScrollEnabled = enabled;
    m_autoRampSec = 0.0;
    m_autoPhysAccum = 0.0;
    if (m_autoScrollEnabled)
        ensureAnimationRunning();
    Q_EMIT autoScrollStateChanged(m_autoScrollEnabled);
}

void SmoothMangaCanvas::setAutoScrollSpeed(int speed1To10) {
    m_autoScrollSpeed = std::clamp(speed1To10, 1, 10);
}

void SmoothMangaCanvas::stopMotion() {
    m_dpadDirY = 0;
    m_stickX = 0.0;
    m_stickY = 0.0;
    m_dpadHoldSec = 0.0;
    m_velX = 0.0;
    m_velY = 0.0;
    m_trackpadFlingActive = false;
    m_edgeOverscrollAccum = 0.0;
    m_touchDown = false;
    m_touchDragged = false;
    if (m_autoScrollEnabled) {
        m_autoScrollEnabled = false;
        Q_EMIT autoScrollStateChanged(false);
    }
    m_animating = false;
    if (m_fallbackTick)
        m_fallbackTick->stop();
}

bool SmoothMangaCanvas::isMoving() const {
    return m_animating || hasActiveScrollDriver() || std::fabs(m_velX) >= 4.0 || std::fabs(m_velY) >= 4.0;
}

void SmoothMangaCanvas::resetPerfStats() {
    m_perfFrames = 0;
    m_perfTotalMs = 0.0;
    m_perfMaxMs = 0.0;
    m_perfDropped = 0;
    m_perfTotalDrawMs = 0.0;
    m_perfTotalUploadMs = 0.0;
    m_perfUploadedPages = 0;
    m_perfGrayscalePages = 0;
    m_perfPboUploads = 0;
    m_perfMipmapPages = 0;
    m_perfCropGainSum = 0.0;
    m_perfCropCount = 0;
}

MangaScrollPerfStats SmoothMangaCanvas::perfStats() const {
    MangaScrollPerfStats s;
    s.frameCount = m_perfFrames;
    s.avgFrameMs = (m_perfFrames > 0) ? (m_perfTotalMs / static_cast<double>(m_perfFrames)) : 0.0;
    s.maxFrameMs = m_perfMaxMs;
    s.droppedFrames = m_perfDropped;
    s.avgGpuDrawMs = (m_perfFrames > 0) ? (m_perfTotalDrawMs / static_cast<double>(m_perfFrames)) : 0.0;
    s.totalUploadMs = m_perfTotalUploadMs;
    s.uploadedPages = m_perfUploadedPages;
    s.grayscalePages = m_perfGrayscalePages;
    s.pboUploads = m_perfPboUploads;
    s.mipmapPages = m_perfMipmapPages;
    for (auto it = m_gpuPages.cbegin(); it != m_gpuPages.cend(); ++it)
        s.totalVramBytes += it.value().vramBytes;
    s.avgCropGainPct = (m_perfCropCount > 0) ? (m_perfCropGainSum / static_cast<double>(m_perfCropCount)) : 0.0;
    return s;
}

void SmoothMangaCanvas::recomputeLayout(bool preserveFocusPage, int anchorPage) {
    const double vpW = static_cast<double>(std::max(320, width()));
    const double vpH = static_cast<double>(std::max(240, height()));
    const double zoom = static_cast<double>(m_zoomPercent) / 100.0;

    double anchorOffsetRatio = 0.0;
    if (preserveFocusPage && anchorPage >= 0 && anchorPage < m_slots.size() && m_slots[anchorPage].height > 1.0) {
        anchorOffsetRatio = std::clamp((m_scrollY - m_slots[anchorPage].topY) / m_slots[anchorPage].height, 0.0, 1.0);
    }

    m_slots.clear();
    m_totalWidth = vpW;
    m_totalHeight = 0.0;

    if (m_pageCount <= 0)
        return;

    auto computePageSize = [&](int idx) -> QSizeF {
        const auto it = m_pageImages.constFind(idx);
        const QRectF uv = effectiveUvRectForPage(idx);
        const double srcW = (it != m_pageImages.cend() && it.value().width() > 0)
                                ? (static_cast<double>(it.value().width()) * uv.width())
                                : 800.0;
        const double srcH = (it != m_pageImages.cend() && it.value().height() > 0)
                                ? (static_cast<double>(it.value().height()) * uv.height())
                                : 1140.0;
        if (m_viewMode == MangaViewMode::PanelFlow) {
            const double maxW = std::max(320.0, (vpW - 16.0) * zoom);
            const double maxH = std::max(240.0, (vpH - 12.0) * zoom);
            const double scale = std::min(maxW / std::max(1.0, srcW), maxH / std::max(1.0, srcH));
            return QSizeF(srcW * scale, srcH * scale);
        }
        if (m_viewMode == MangaViewMode::FitHeight) {
            const double targetH = std::max(240.0, vpH * zoom);
            const double targetW = targetH * (srcW / std::max(1.0, srcH));
            return QSizeF(targetW, targetH);
        }
        const double baseW = std::max(320.0, (vpW - 12.0) * zoom);
        const double targetH = (it != m_pageImages.cend())
                                   ? (baseW * (srcH / std::max(1.0, srcW)))
                                   : std::max(520.0, vpH * 0.92);
        return QSizeF(baseW, targetH);
    };

    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        m_slots.resize(m_pageCount);
        double curY = 0.0;
        double maxW = vpW;
        for (int i = 0; i < m_pageCount; ++i) {
            const QSizeF sz = computePageSize(i);
            m_slots[i] = PageLayoutSlot{curY, sz.width(), sz.height()};
            maxW = std::max(maxW, sz.width());
            curY += sz.height() + kPageGapLogical;
        }
        m_totalWidth = maxW;
        m_totalHeight = std::max(0.0, curY - kPageGapLogical);
    } else {
        const int idx = std::clamp(m_singlePageIdx, 0, m_pageCount - 1);
        const QSizeF sz = computePageSize(idx);
        m_slots.resize(1);
        const double topY = (sz.height() < vpH) ? ((vpH - sz.height()) * 0.5) : 0.0;
        m_slots[0] = PageLayoutSlot{topY, sz.width(), sz.height()};
        m_totalWidth = std::max(vpW, sz.width());
        m_totalHeight = std::max(vpH, sz.height());
    }

    if (preserveFocusPage && anchorPage >= 0 && anchorPage < m_slots.size()) {
        m_scrollY = std::clamp(m_slots[anchorPage].topY + anchorOffsetRatio * m_slots[anchorPage].height,
                               0.0, maxScrollY());
    } else {
        m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    }
    m_scrollX = std::clamp(m_scrollX, 0.0, maxScrollX());
}

void SmoothMangaCanvas::deleteGpuPage(int pageIndex) {
    auto it = m_gpuPages.find(pageIndex);
    if (it == m_gpuPages.end())
        return;
    const bool alreadyCur = (m_glReady && context() && QOpenGLContext::currentContext() == context());
    const bool canMake = (!alreadyCur && m_glReady && context());
    if (canMake)
        makeCurrent();
    if (alreadyCur || canMake) {
        for (const auto &sl : it.value().slices) {
            if (sl.texId != 0)
                glDeleteTextures(1, &sl.texId);
        }
    }
    if (canMake)
        doneCurrent();
    m_gpuPages.erase(it);
}

void SmoothMangaCanvas::clearAllGpuTextures() {
    if (m_gpuPages.isEmpty())
        return;
    const bool alreadyCur = (m_glReady && context() && QOpenGLContext::currentContext() == context());
    const bool canMake = (!alreadyCur && m_glReady && context());
    if (canMake)
        makeCurrent();
    if (alreadyCur || canMake) {
        for (auto it = m_gpuPages.begin(); it != m_gpuPages.end(); ++it) {
            for (const auto &sl : it.value().slices) {
                if (sl.texId != 0)
                    glDeleteTextures(1, &sl.texId);
            }
        }
    }
    if (canMake)
        doneCurrent();
    m_gpuPages.clear();
}

void SmoothMangaCanvas::evictDistantGpuPages(int centerPage) {
    while (m_gpuPages.size() > kMaxCachedGpuPages) {
        int worstKey = -1;
        quint64 oldestFrame = UINT64_MAX;
        for (auto it = m_gpuPages.cbegin(); it != m_gpuPages.cend(); ++it) {
            if (std::abs(it.key() - centerPage) <= 2)
                continue;
            if (it.value().lastUsedFrame < oldestFrame) {
                oldestFrame = it.value().lastUsedFrame;
                worstKey = it.key();
            }
        }
        if (worstKey < 0)
            break;
        for (const auto &sl : m_gpuPages.value(worstKey).slices) {
            if (sl.texId != 0)
                glDeleteTextures(1, &sl.texId);
        }
        m_gpuPages.remove(worstKey);
    }
}

QImage SmoothMangaCanvas::renderPlaceholderImage(int pageIndex, const QString &text, int physW, int physH) const {
    const int w = std::clamp(physW, 256, 1024);
    const int h = std::clamp(physH, 200, 768);
    QImage img(w, h, QImage::Format_RGBA8888);
    img.fill(m_bgColor.lighter(115));
    QPainter p(&img);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QFont f = p.font();
    f.setPixelSize(24);
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    p.setFont(f);
    p.setPen(QColor(148, 163, 184));
    const QString label = text.isEmpty()
                              ? QStringLiteral("Loading page %1 / %2…").arg(pageIndex + 1).arg(std::max(1, m_pageCount))
                              : text;
    p.drawText(img.rect().adjusted(28, 28, -28, -28), Qt::AlignCenter | Qt::TextWordWrap, label);
    return img;
}

void SmoothMangaCanvas::uploadImageToEntry(const QImage &img, bool isGray, PageGpuEntry &entry, bool isMessage) {
    QElapsedTimer upTimer;
    upTimer.start();

    entry.slices.clear();
    entry.imgW = img.width();
    entry.imgH = img.height();
    entry.isMessage = isMessage;
    entry.vramBytes = 0;
    entry.lastUsedFrame = m_frameSeq;

    const bool useR8 = (!isMessage && isGray && m_grayscaleFastPath && m_supportsR8);
    const bool useMipmaps = (!isMessage && m_antiMoireFilter && m_supportsGles3);
    const bool usePbo = (m_supportsGles3 && m_pboUploadEnabled && m_pboRing[0] != 0);
    entry.isGrayscale = useR8;
    entry.hasMipmaps = useMipmaps;

    const QImage ready = useR8
                             ? ((img.format() == QImage::Format_Grayscale8) ? img : extractGrayscaleFast(img))
                             : ((img.format() == QImage::Format_RGBA8888) ? img : img.convertToFormat(QImage::Format_RGBA8888));

    const int w = ready.width();
    const int totalH = ready.height();
    bool anyPboUsed = false;
    for (int y = 0; y < totalH; y += kMaxSlicePx) {
        const int sliceH = std::min(kMaxSlicePx, totalH - y);
        const QImage sub = (y == 0 && sliceH == totalH)
                               ? ready
                               : ready.copy(0, y, w, sliceH);
        GLuint texId = 0;
        glGenTextures(1, &texId);
        glBindTexture(GL_TEXTURE_2D, texId);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        useMipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        const int bpp = useR8 ? 1 : 4;
        const GLint internalFmt = useR8 ? GL_R8 : GL_RGBA;
        const GLenum pixelFmt = useR8 ? GL_RED : GL_RGBA;
        const qsizetype tightRowBytes = static_cast<qsizetype>(sub.width()) * bpp;
        const qsizetype byteCount = tightRowBytes * sub.height();
        glPixelStorei(GL_UNPACK_ALIGNMENT, useR8 ? 1 : 4);

        bool uploadedViaPbo = false;
        if (usePbo && byteCount > 0) {
            const GLuint pbo = m_pboRing[m_pboCursor];
            m_pboCursor = (m_pboCursor + 1) % kPboRingSize;
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
            // Orphan previous buffer storage so Adreno 610 DMA runs asynchronously with zero CPU stall
            glBufferData(GL_PIXEL_UNPACK_BUFFER, static_cast<GLsizeiptr>(byteCount), nullptr, GL_STREAM_DRAW);
            void *mapped = glMapBufferRange(GL_PIXEL_UNPACK_BUFFER, 0, static_cast<GLsizeiptr>(byteCount),
                                            GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
            if (mapped) {
                auto *dst = static_cast<uchar *>(mapped);
                if (sub.bytesPerLine() == tightRowBytes) {
                    std::memcpy(dst, sub.constBits(), static_cast<size_t>(byteCount));
                } else {
                    for (int row = 0; row < sub.height(); ++row)
                        std::memcpy(dst + row * tightRowBytes, sub.constScanLine(row), static_cast<size_t>(tightRowBytes));
                }
                glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);
                glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, sub.width(), sub.height(), 0,
                             pixelFmt, GL_UNSIGNED_BYTE, nullptr);
                uploadedViaPbo = true;
                anyPboUsed = true;
            }
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        }

        if (!uploadedViaPbo) {
            if (sub.bytesPerLine() == tightRowBytes) {
                glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, sub.width(), sub.height(), 0,
                             pixelFmt, GL_UNSIGNED_BYTE, sub.constBits());
            } else {
                QByteArray tight;
                tight.resize(byteCount);
                for (int row = 0; row < sub.height(); ++row)
                    std::memcpy(tight.data() + row * tightRowBytes, sub.constScanLine(row), static_cast<size_t>(tightRowBytes));
                glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, sub.width(), sub.height(), 0,
                             pixelFmt, GL_UNSIGNED_BYTE, tight.constData());
            }
        }

        if (useMipmaps)
            glGenerateMipmap(GL_TEXTURE_2D);

        glBindTexture(GL_TEXTURE_2D, 0);
        quint64 sliceVram = static_cast<quint64>(byteCount);
        if (useMipmaps)
            sliceVram += sliceVram / 3ULL; // Mipmap pyramid adds ~33% VRAM
        entry.vramBytes += sliceVram;
        entry.slices.append(TextureSlice{texId, y, sliceH, sub.width(), sliceVram});
    }

    if (!isMessage) {
        m_perfTotalUploadMs += static_cast<double>(upTimer.nsecsElapsed()) * 1e-6;
        ++m_perfUploadedPages;
        if (useR8)
            ++m_perfGrayscalePages;
        if (anyPboUsed)
            ++m_perfPboUploads;
        if (useMipmaps)
            ++m_perfMipmapPages;
    }
}

SmoothMangaCanvas::PageGpuEntry *SmoothMangaCanvas::ensurePageTexture(int pageIndex, bool *wasCreated) {
    if (wasCreated)
        *wasCreated = false;
    if (!m_glReady || pageIndex < 0)
        return nullptr;

    auto it = m_gpuPages.find(pageIndex);
    if (it != m_gpuPages.end()) {
        it.value().lastUsedFrame = m_frameSeq;
        return &it.value();
    }

    PageGpuEntry entry;
    const auto imgIt = m_pageImages.constFind(pageIndex);
    if (imgIt != m_pageImages.cend() && !imgIt.value().isNull()) {
        uploadImageToEntry(imgIt.value(), m_pageIsGray.value(pageIndex, false), entry, false);
    } else {
        const QString msg = m_pageMessages.value(pageIndex);
        const QImage ph = renderPlaceholderImage(pageIndex, msg, 768, 512);
        uploadImageToEntry(ph, false, entry, true);
    }

    m_gpuPages.insert(pageIndex, entry);
    evictDistantGpuPages(pageIndex);
    if (wasCreated)
        *wasCreated = true;
    return &m_gpuPages[pageIndex];
}

bool SmoothMangaCanvas::hasActiveScrollDriver() const {
    return m_touchDown || m_dpadDirY != 0 ||
           std::fabs(m_stickX) >= 0.16 || std::fabs(m_stickY) >= 0.16 ||
           m_autoScrollEnabled || m_panelAnimating;
}

void SmoothMangaCanvas::ensureAnimationRunning() {
    if (!m_animating) {
        m_animating = true;
        m_frameClock.restart();
        update();
    }
    if (m_fallbackTick && !m_fallbackTick->isActive())
        m_fallbackTick->start();
}

void SmoothMangaCanvas::stepScrollPhysics() {
    if (!m_animating && !hasActiveScrollDriver() && std::fabs(m_velX) < 4.0 && std::fabs(m_velY) < 4.0)
        return;

    const qint64 ns = m_frameClock.isValid() ? m_frameClock.nsecsElapsed() : 16666667LL;
    m_frameClock.restart();
    const double rawMs = static_cast<double>(ns) / 1e6;
    const double dtSec = std::clamp(rawMs / 1000.0, 0.002, 0.050);

    if (rawMs > 1.0 && rawMs < 150.0 && (hasActiveScrollDriver() || std::fabs(m_velY) > 10.0 || std::fabs(m_velX) > 10.0)) {
        ++m_perfFrames;
        m_perfTotalMs += rawMs;
        if (rawMs > m_perfMaxMs)
            m_perfMaxMs = rawMs;
        if (rawMs > 24.0)
            ++m_perfDropped;
    }

    if (m_panelAnimating) {
        m_panelAnimSec += dtSec;
        const double t = std::clamp(m_panelAnimSec / kPanelAnimDurationSec, 0.0, 1.0);
        // Smooth cubic ease-out GPU camera glide between manga panels
        const double ease = 1.0 - std::pow(1.0 - t, 3.0);
        const auto lerp = [ease](double a, double b) { return a + (b - a) * ease; };
        m_panelCurrUv = QRectF(
            lerp(m_panelStartUv.x(), m_panelTargetUv.x()),
            lerp(m_panelStartUv.y(), m_panelTargetUv.y()),
            lerp(m_panelStartUv.width(), m_panelTargetUv.width()),
            lerp(m_panelStartUv.height(), m_panelTargetUv.height()));
        recomputeLayout(false, -1);
        if (t >= 1.0) {
            m_panelCurrUv = m_panelTargetUv;
            m_panelAnimating = false;
            m_panelAnimSec = 0.0;
            recomputeLayout(false, -1);
        }
        return;
    }

    if (m_touchDown)
        return;

    const double maxPxPerSec = 180.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 110.0;
    const double accel = static_cast<double>(std::clamp(m_accelPct, 0, 100)) / 100.0;
    const double curveExp = 1.0 + 2.0 * accel;
    double targetVelX = 0.0;
    double targetVelY = 0.0;
    bool hasTargetY = false;
    bool hasTargetX = false;

    constexpr double kDeadzone = 0.16;
    if (std::fabs(m_stickY) >= kDeadzone) {
        const double norm = (m_stickY > 0.0 ? (m_stickY - kDeadzone) : (m_stickY + kDeadzone)) / (1.0 - kDeadzone);
        const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
        targetVelY = curved * maxPxPerSec;
        hasTargetY = true;
    }
    if (std::fabs(m_stickX) >= kDeadzone && maxScrollX() > 2.0) {
        const double norm = (m_stickX > 0.0 ? (m_stickX - kDeadzone) : (m_stickX + kDeadzone)) / (1.0 - kDeadzone);
        const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
        targetVelX = curved * maxPxPerSec;
        hasTargetX = true;
    }

    if (m_dpadDirY != 0) {
        m_dpadHoldSec = std::min(2.0, m_dpadHoldSec + dtSec);
        const double rampSec = 0.14 + 0.68 * accel;
        const double t = std::clamp(m_dpadHoldSec / rampSec, 0.0, 1.0);
        const double smoothEase = 0.22 + 0.78 * (t * t * (3.0 - 2.0 * t));
        targetVelY = static_cast<double>(m_dpadDirY) * maxPxPerSec * smoothEase;
        hasTargetY = true;
    } else {
        m_dpadHoldSec = 0.0;
    }

    if (!hasTargetY && m_autoScrollEnabled) {
        static constexpr double kAutoPhysPxPerSec[10] = {
            15.0, 20.0, 30.0, 60.0, 120.0, 180.0, 240.0, 300.0, 420.0, 600.0
        };
        const qreal dpr = std::max(1.0, devicePixelRatioF());
        const double physPerSec = kAutoPhysPxPerSec[std::clamp(m_autoScrollSpeed, 1, 10) - 1];
        m_autoRampSec = std::min(1.0, m_autoRampSec + dtSec);
        if (m_autoRampSec >= 0.22 && rawMs >= 10.0 && rawMs <= 24.0) {
            m_autoPhysAccum += physPerSec / 60.0;
            const double wholePhys = std::floor(m_autoPhysAccum);
            m_autoPhysAccum -= wholePhys;
            const double dy = wholePhys / dpr;
            m_velY = physPerSec / dpr;
            if (dy > 0.0) {
                const double maxY = maxScrollY();
                if (m_scrollY >= maxY - 0.5 && maxY > 0.0) {
                    if (m_viewMode == MangaViewMode::ContinuousScroll) {
                        m_edgeOverscrollAccum += dy;
                        if (m_edgeOverscrollAccum >= 48.0) {
                            m_edgeOverscrollAccum = 0.0;
                            Q_EMIT overscrollEdge(+1);
                        }
                    } else {
                        setAutoScrollEnabled(false);
                        m_velY = 0.0;
                    }
                } else {
                    setScrollPos(m_scrollX, m_scrollY + dy, true);
                }
            }
            return;
        }
        const double t = std::clamp(m_autoRampSec / 0.22, 0.0, 1.0);
        targetVelY = (physPerSec / dpr) * (0.25 + 0.75 * t);
        hasTargetY = true;
    }

    const double effectiveDampAccel =
        (!hasTargetY && !hasTargetX && m_trackpadFlingActive)
            ? (static_cast<double>(std::clamp(m_trackpadAccel, 0, 100)) / 100.0)
            : accel;
    if (hasTargetY || hasTargetX)
        m_trackpadFlingActive = false;
    const double followRate = 22.0 - 11.0 * accel;
    const double dampRate = 9.5 - 4.0 * effectiveDampAccel;
    const double alpha = 1.0 - std::exp(-dtSec * followRate);
    const double damp = std::exp(-dtSec * dampRate);

    if (hasTargetY)
        m_velY += (targetVelY - m_velY) * alpha;
    else
        m_velY *= damp;

    if (hasTargetX)
        m_velX += (targetVelX - m_velX) * alpha;
    else
        m_velX *= damp;

    if (!hasTargetY && !hasTargetX && std::fabs(m_velY) < 4.0 && std::fabs(m_velX) < 4.0) {
        m_velX = 0.0;
        m_velY = 0.0;
        m_trackpadFlingActive = false;
        m_animating = false;
        if (m_fallbackTick)
            m_fallbackTick->stop();
        return;
    }

    scrollByPixels(m_velX * dtSec, m_velY * dtSec);
}

void SmoothMangaCanvas::initializeGL() {
    initializeOpenGLFunctions();
    const auto fmt = context() ? context()->format() : QSurfaceFormat{};
    // OpenGL ES 3.0+ (Adreno 610 Freedreno is GLES 3.2!) or desktop GL 3.0+ supports GL_R8, PBOs & NPOT mipmaps natively
    m_supportsGles3 = (fmt.majorVersion() >= 3);
    m_supportsR8 = m_supportsGles3;

    if (m_supportsGles3 && m_pboRing[0] == 0) {
        glGenBuffers(kPboRingSize, m_pboRing);
        m_pboCursor = 0;
    }

    m_prog.removeAllShaders();
    m_prog.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertShaderSrc);
    m_prog.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragShaderSrc);
    m_prog.link();
    m_attrPos = m_prog.attributeLocation("aPos");
    m_attrUv = m_prog.attributeLocation("aUv");
    m_unifRect = m_prog.uniformLocation("uRect");
    m_unifUvRect = m_prog.uniformLocation("uUvRect");
    m_unifTex = m_prog.uniformLocation("uTex");
    m_unifIsGray = m_prog.uniformLocation("uIsGray");
    m_unifTint = m_prog.uniformLocation("uTintRgb");
    m_unifContrast = m_prog.uniformLocation("uContrast");
    m_unifAntiMoire = m_prog.uniformLocation("uAntiMoire");
    m_unifMoireStep = m_prog.uniformLocation("uMoireStep");
    m_glReady = m_prog.isLinked();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void SmoothMangaCanvas::resizeGL(int, int) {
    recomputeLayout(true, pageIndexAtViewportCenter());
}

void SmoothMangaCanvas::paintGL() {
    if (m_animating)
        stepScrollPhysics();

    QElapsedTimer drawTimer;
    drawTimer.start();

    ++m_frameSeq;
    const qreal dpr = std::max(1.0, devicePixelRatioF());
    const int viewW = std::max(1, width());
    const int viewH = std::max(1, height());
    const int physViewW = std::max(1, static_cast<int>(std::lround(viewW * dpr)));
    const int physViewH = std::max(1, static_cast<int>(std::lround(viewH * dpr)));
    glViewport(0, 0, physViewW, physViewH);
    glClearColor(m_bgColor.redF(), m_bgColor.greenF(), m_bgColor.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_glReady || m_slots.isEmpty())
        return;

    const double renderXPhys = std::round(m_scrollX * dpr);
    const double renderYPhys = std::round(m_scrollY * dpr);
    const double renderY = renderYPhys / dpr;

    static constexpr GLfloat kQuadPos[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };
    static constexpr GLfloat kQuadUv[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };

    m_prog.bind();
    m_prog.enableAttributeArray(m_attrPos);
    m_prog.enableAttributeArray(m_attrUv);
    m_prog.setAttributeArray(m_attrPos, GL_FLOAT, kQuadPos, 2);
    m_prog.setAttributeArray(m_attrUv, GL_FLOAT, kQuadUv, 2);
    m_prog.setUniformValue(m_unifTex, 0);
    glActiveTexture(GL_TEXTURE0);

    const QVector3D tint = tintForWarmth(m_warmthPreset);
    const float contrast = m_crispInkBoost ? 1.18f : 1.0f;

    bool uploadedAny = false;
    int lastVisiblePage = -1;
    int firstVisiblePage = -1;

    const int slotCount = m_slots.size();
    for (int sIdx = 0; sIdx < slotCount; ++sIdx) {
        const auto &slot = m_slots.at(sIdx);
        if (slot.topY + slot.height < renderY - 2.0 || slot.topY > renderY + viewH + 2.0)
            continue;

        const int pageIndex = (m_viewMode == MangaViewMode::ContinuousScroll) ? sIdx : m_singlePageIdx;
        if (firstVisiblePage < 0)
            firstVisiblePage = pageIndex;
        lastVisiblePage = pageIndex;

        bool created = false;
        PageGpuEntry *entry = ensurePageTexture(pageIndex, &created);
        if (created)
            uploadedAny = true;
        if (!entry || entry->slices.isEmpty() || entry->imgH <= 0)
            continue;

        const QRectF uvPage = entry->isMessage ? QRectF(0.0, 0.0, 1.0, 1.0) : effectiveUvRectForPage(pageIndex);
        const double cropTopPx = uvPage.top() * static_cast<double>(entry->imgH);
        const double cropBotPx = uvPage.bottom() * static_cast<double>(entry->imgH);
        const double cropSpanPx = std::max(1.0, cropBotPx - cropTopPx);

        const double pagePhysW = std::round(slot.width * dpr);
        const double pagePhysH = std::round(slot.height * dpr);
        const double pageLeftPhys = (pagePhysW < physViewW)
                                        ? std::round((physViewW - pagePhysW) * 0.5)
                                        : -renderXPhys;
        const double pageTopPhys = std::round(slot.topY * dpr) - renderYPhys;

        m_prog.setUniformValue(m_unifIsGray, entry->isGrayscale ? 1 : 0);
        m_prog.setUniformValue(m_unifTint, entry->isMessage ? QVector3D(1.0f, 1.0f, 1.0f) : tint);
        m_prog.setUniformValue(m_unifContrast, entry->isMessage ? 1.0f : contrast);

        for (const auto &sl : entry->slices) {
            if (sl.texId == 0)
                continue;
            // Intersect this vertical slice [sl.srcY, sl.srcY + sl.srcH] with the cropped Y window [cropTopPx, cropBotPx]
            const double visStart = std::max(static_cast<double>(sl.srcY), cropTopPx);
            const double visEnd = std::min(static_cast<double>(sl.srcY + sl.srcH), cropBotPx);
            if (visEnd <= visStart + 0.5)
                continue;

            const double outTopFrac = (visStart - cropTopPx) / cropSpanPx;
            const double outHFrac = (visEnd - visStart) / cropSpanPx;
            const double slTopPhys = pageTopPhys + outTopFrac * pagePhysH;
            const double slHPhys = outHFrac * pagePhysH;
            if (slTopPhys + slHPhys < -2.0 || slTopPhys > physViewH + 2.0)
                continue;

            const float uvY0 = static_cast<float>((visStart - static_cast<double>(sl.srcY)) / std::max(1, sl.srcH));
            const float uvYH = static_cast<float>((visEnd - visStart) / std::max(1, sl.srcH));
            const float uvX0 = static_cast<float>(uvPage.left());
            const float uvXW = static_cast<float>(uvPage.width());

            const float ndcLeft = -1.0f + static_cast<float>(2.0 * pageLeftPhys / static_cast<double>(physViewW));
            const float ndcW = static_cast<float>(2.0 * pagePhysW / static_cast<double>(physViewW));
            const float ndcTop = 1.0f - static_cast<float>(2.0 * slTopPhys / static_cast<double>(physViewH));
            const float ndcH = -static_cast<float>(2.0 * slHPhys / static_cast<double>(physViewH));

            // Activate 4-tap rotated-grid anti-moiré when downscaling manga scans (>1.08x)
            const double downscaleX = (static_cast<double>(uvXW) * sl.srcW) / std::max(1.0, pagePhysW);
            const double downscaleY = (static_cast<double>(uvYH) * sl.srcH) / std::max(1.0, slHPhys);
            const bool applyMoire = (m_antiMoireFilter && !entry->isMessage &&
                                     (downscaleX > 1.08 || downscaleY > 1.08));
            m_prog.setUniformValue(m_unifAntiMoire, applyMoire ? 1 : 0);
            if (applyMoire) {
                m_prog.setUniformValue(m_unifMoireStep,
                                       QVector2D(static_cast<float>(static_cast<double>(uvXW) / std::max(1.0, pagePhysW)),
                                                 static_cast<float>(static_cast<double>(uvYH) / std::max(1.0, slHPhys))));
            }

            m_prog.setUniformValue(m_unifRect, QVector4D(ndcLeft, ndcTop, ndcW, ndcH));
            m_prog.setUniformValue(m_unifUvRect, QVector4D(uvX0, uvY0, uvXW, uvYH));
            glBindTexture(GL_TEXTURE_2D, sl.texId);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }

    if (!uploadedAny && m_viewMode == MangaViewMode::ContinuousScroll) {
        if (m_velY >= 0.0 && lastVisiblePage >= 0 && lastVisiblePage + 1 < m_pageCount &&
            m_pageImages.contains(lastVisiblePage + 1) && !m_gpuPages.contains(lastVisiblePage + 1)) {
            ensurePageTexture(lastVisiblePage + 1);
        } else if (m_velY < 0.0 && firstVisiblePage > 0 &&
                   m_pageImages.contains(firstVisiblePage - 1) && !m_gpuPages.contains(firstVisiblePage - 1)) {
            ensurePageTexture(firstVisiblePage - 1);
        }
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    m_prog.disableAttributeArray(m_attrPos);
    m_prog.disableAttributeArray(m_attrUv);
    m_prog.release();

    if (m_animating && m_perfFrames > 0)
        m_perfTotalDrawMs += static_cast<double>(drawTimer.nsecsElapsed()) / 1e6;
}

void SmoothMangaCanvas::onFrameSwapped() {
    if (m_animating && (hasActiveScrollDriver() || std::fabs(m_velX) >= 4.0 || std::fabs(m_velY) >= 4.0)) {
        update();
    } else if (m_animating && !hasActiveScrollDriver()) {
        m_velX = 0.0;
        m_velY = 0.0;
        m_animating = false;
        if (m_fallbackTick)
            m_fallbackTick->stop();
    }
}

void SmoothMangaCanvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (event->position().x() >= width() - 78) {
            QOpenGLWidget::mousePressEvent(event);
            return;
        }
        m_touchDown = true;
        m_touchDragged = false;
        m_touchPressPos = event->position();
        m_lastTouchPos = event->position();
        m_touchMoveClock.restart();
        m_touchVelX = 0.0;
        m_touchVelY = 0.0;
        m_velX = 0.0;
        m_velY = 0.0;
        m_trackpadFlingActive = false;
        if (m_autoScrollEnabled)
            setAutoScrollEnabled(false);
        event->accept();
        return;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void SmoothMangaCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (m_touchDown) {
        const QPointF cur = event->position();
        const double dx = m_lastTouchPos.x() - cur.x();
        const double dy = m_lastTouchPos.y() - cur.y();
        const double dtSec = std::clamp(static_cast<double>(m_touchMoveClock.nsecsElapsed()) / 1e9, 0.004, 0.10);
        m_touchMoveClock.restart();
        m_lastTouchPos = cur;
        if ((cur - m_touchPressPos).manhattanLength() > 10.0)
            m_touchDragged = true;
        if (std::fabs(dx) >= 0.5 || std::fabs(dy) >= 0.5) {
            m_touchVelX = m_touchVelX * 0.45 + std::clamp(dx / dtSec, -2200.0, 2200.0) * 0.55;
            m_touchVelY = m_touchVelY * 0.45 + std::clamp(dy / dtSec, -2400.0, 2400.0) * 0.55;
            scrollByPixels(dx, dy);
        }
        event->accept();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void SmoothMangaCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (m_touchDown && event->button() == Qt::LeftButton) {
        m_touchDown = false;
        if (m_touchDragged) {
            if (std::fabs(m_touchVelX) > 25.0 || std::fabs(m_touchVelY) > 25.0) {
                m_velX = m_touchVelX;
                m_velY = m_touchVelY;
                ensureAnimationRunning();
            }
        } else {
            Q_EMIT canvasTapped();
            if (m_viewMode != MangaViewMode::ContinuousScroll) {
                const double xRatio = event->position().x() / std::max(1, width());
                if (xRatio < 0.35)
                    Q_EMIT singlePageTapRequested(-1);
                else if (xRatio > 0.65)
                    Q_EMIT singlePageTapRequested(+1);
            }
        }
        m_touchDragged = false;
        event->accept();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void SmoothMangaCanvas::handleWheelEvent(QWheelEvent *event) {
    if (event)
        wheelEvent(event);
}

void SmoothMangaCanvas::wheelEvent(QWheelEvent *event) {
    double dy = 0.0;
    if (!event->pixelDelta().isNull()) {
        dy = -static_cast<double>(event->pixelDelta().y());
    } else if (!event->angleDelta().isNull()) {
        dy = -(static_cast<double>(event->angleDelta().y()) / 120.0) * (28.0 + m_scrollSpeed * 7.0);
    }
    if (std::fabs(dy) > 0.1) {
        if (m_autoScrollEnabled && dy < 0.0)
            setAutoScrollEnabled(false);
        const double maxPxPerSec = 180.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 110.0;
        const double impulseVel = std::clamp(dy * 9.5, -maxPxPerSec, maxPxPerSec);
        m_velY = m_velY * 0.35 + impulseVel * 0.65;
        ensureAnimationRunning();
        event->accept();
        return;
    }
    QOpenGLWidget::wheelEvent(event);
}

} // namespace duomanga
