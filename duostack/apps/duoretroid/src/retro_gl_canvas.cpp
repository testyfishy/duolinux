#include "retro_gl_canvas.h"

#include <QMouseEvent>
#include <QShowEvent>
#include <QSurfaceFormat>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <time.h>

#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

namespace duoretroid {

namespace {

int64_t monotonicNowNs() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

const char *kVertSrc = R"(
attribute vec2 aPos;
attribute vec2 aUV;
varying vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// Unified Adreno 610 FP16-optimized GLES fragment shader:
//   - Uses mediump (native 2x-rate FP16 on Adreno 610) for color/filter math while keeping highp texel UVs
//   - Branchless LCD Grid (replaces 4x smoothstep) & branchless CRT scanlines (replaces trig sin())
//   - Zero-cost BGR->RGB swizzle for native XRGB8888 cores (uSwizzleBGR == 1)
const char *kFragSrc = R"(
#ifdef GL_ES
precision mediump float;
#endif
uniform sampler2D uTex;
uniform highp vec2 uSrcSize;
uniform highp vec2 uScale;
uniform int uMode;
uniform int uSwizzleBGR;
varying highp vec2 vUV;

mediump vec3 sampleSrc(highp vec2 uv) {
    mediump vec4 s = texture2D(uTex, uv);
    return (uSwizzleBGR != 0) ? s.bgr : s.rgb;
}

void main() {
    highp vec2 uv = vUV;
    if (uMode == 0) {
        // True Sharp Bilinear: clamp interpolation strictly to the 1-output-pixel transition band between texels
        highp vec2 texel = vUV * uSrcSize;
        highp vec2 texelFloor = floor(texel);
        mediump vec2 f = texel - texelFloor;
        mediump vec2 sharpScale = max(vec2(1.0), floor(uScale));
        mediump vec2 regionRange = 0.5 - 0.5 / sharpScale;
        mediump vec2 centerDist = f - 0.5;
        mediump vec2 fMod = (centerDist - clamp(centerDist, -regionRange, regionRange)) * sharpScale + 0.5;
        uv = (texelFloor + fMod) / uSrcSize;
    }

    mediump vec3 col = sampleSrc(uv);

    if (uMode == 2) {
        mediump vec2 cell = fract(vUV * uSrcSize);
        mediump vec2 edge = min(cell, 1.0 - cell);
        mediump vec2 g = clamp(edge * 11.0, 0.0, 1.0);
        col *= mix(0.84, 1.0, g.x * g.y);
    } else if (uMode == 3) {
        mediump float tri = abs(fract(vUV.y * uSrcSize.y) - 0.5) * 2.0;
        col *= (0.86 + 0.14 * tri);
    }
    gl_FragColor = vec4(col, 1.0);
}
)";

QImage packetToQImage(const FramePacket &pkt) {
    if (pkt.width <= 0 || pkt.height <= 0 || pkt.pixels.empty())
        return {};
    const int bpp = (pkt.format == FramePixelFormat::Rgb565) ? 2 : 4;
    const int stride = (pkt.pitchBytes >= pkt.width * bpp) ? pkt.pitchBytes : (pkt.width * bpp);
    if (pkt.format == FramePixelFormat::Rgb565) {
        QImage img(pkt.pixels.data(), pkt.width, pkt.height, stride, QImage::Format_RGB16);
        return img.convertToFormat(QImage::Format_RGB888);
    }
    if (pkt.format == FramePixelFormat::Xrgb8888) {
        QImage img(pkt.pixels.data(), pkt.width, pkt.height, stride, QImage::Format_RGB32);
        return img.convertToFormat(QImage::Format_RGB888);
    }
    QImage img(pkt.pixels.data(), pkt.width, pkt.height, stride, QImage::Format_RGBA8888);
    return img.copy();
}

} // namespace

RetroGlCanvas::RetroGlCanvas(QWidget *parent, int swapInterval)
    : QOpenGLWidget(parent) {
    // Opaque surface hints KWin Wayland toward lower-overhead compositing / direct scanout.
    // DSI-1 uses swapInterval=1 (1:1 Wayland wl_surface.frame VBlank lock);
    // DP-1 uses swapInterval=0 so out-of-phase secondary updates never stall DSI-1!
    QSurfaceFormat fmt = format();
    fmt.setAlphaBufferSize(0);
    fmt.setSwapInterval(swapInterval);
    setFormat(fmt);

    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::StrongFocus);

    connect(this, &QOpenGLWidget::frameSwapped, this, [this]() {
        Q_EMIT vblankSwapped(static_cast<qint64>(monotonicNowNs()), static_cast<quint64>(m_paintedSeq));
        // Only self-pump continuously if legacy blocking VBlank-wait mode is requested;
        // in decoupled PLL hrtimer mode, stageFramePacket() triggers exactly 1 update() per new frame!
        static const bool legacyPump = (std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT") != nullptr &&
                                        std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT")[0] == '1');
        if (legacyPump && m_vblankPumpEnabled && isVisible()) {
            update();
        }
    });
}

void RetroGlCanvas::setVBlankPumpEnabled(bool enabled) {
    if (m_vblankPumpEnabled == enabled)
        return;
    m_vblankPumpEnabled = enabled;
    if (enabled && isVisible())
        update();
}

void RetroGlCanvas::stageFramePacket(const std::shared_ptr<const FramePacket> &packet) {
    if (!packet || packet->width <= 0 || packet->height <= 0 || packet->pixels.empty())
        return;
    {
        std::lock_guard<std::mutex> lk(m_stagedMtx);
        m_stagedFrame = packet;
    }
    if (!m_vblankPumpEnabled) {
        presentFrame(packet);
    } else if (isVisible()) {
        static const bool legacyPump = (std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT") != nullptr &&
                                        std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT")[0] == '1');
        if (!legacyPump)
            update();
    }
}

RetroGlCanvas::~RetroGlCanvas() {
    makeCurrent();
    if (m_tex != 0) {
        glDeleteTextures(1, &m_tex);
        m_tex = 0;
    }
    delete m_prog;
    m_prog = nullptr;
    doneCurrent();
}

bool RetroGlCanvas::usingHardwareCrc32() {
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
    return true;
#else
    return false;
#endif
}

uint64_t RetroGlCanvas::computeSliceHash64(const uint8_t *base, int width, int height, int bpp, size_t strideBytes) {
    if (!base || width <= 0 || height <= 0 || bpp <= 0)
        return 0;
    const size_t rowBytes = static_cast<size_t>(width) * static_cast<size_t>(bpp);
    if (strideBytes < rowBytes)
        strideBytes = rowBytes;

#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
    // Dual-lane hardware ARMv8 CRC32C (__crc32cd): hashes 96 KB RGB565 NDS slice in <12 us on Cortex-A73!
    uint32_t c0 = 0xFFFFFFFFu;
    uint32_t c1 = 0x9E3779B9u;
    auto hashSpan = [&](const uint8_t *p, size_t n) {
        size_t i = 0;
        for (; i + 16 <= n; i += 16) {
            uint64_t w0 = 0, w1 = 0;
            std::memcpy(&w0, p + i, 8);
            std::memcpy(&w1, p + i + 8, 8);
            c0 = __crc32cd(c0, w0);
            c1 = __crc32cd(c1, w1);
        }
        if (i + 8 <= n) {
            uint64_t w0 = 0;
            std::memcpy(&w0, p + i, 8);
            c0 = __crc32cd(c0, w0);
            i += 8;
        }
        if (i + 4 <= n) {
            uint32_t w = 0;
            std::memcpy(&w, p + i, 4);
            c1 = __crc32cw(c1, w);
            i += 4;
        }
        if (i + 2 <= n) {
            uint16_t h = 0;
            std::memcpy(&h, p + i, 2);
            c0 = __crc32ch(c0, h);
            i += 2;
        }
        if (i < n) {
            c1 = __crc32cb(c1, p[i]);
        }
    };
    if (strideBytes == rowBytes) {
        hashSpan(base, rowBytes * static_cast<size_t>(height));
    } else {
        for (int y = 0; y < height; ++y)
            hashSpan(base + static_cast<size_t>(y) * strideBytes, rowBytes);
    }
    return (static_cast<uint64_t>(c1) << 32) | static_cast<uint64_t>(c0);
#else
    // Fast portable 64-bit unrolled mixer fallback (non-ARMv8-CRC targets)
    uint64_t h0 = 0xcbf29ce484222325ULL;
    uint64_t h1 = 0x9e3779b97f4a7c15ULL;
    auto hashSpan = [&](const uint8_t *p, size_t n) {
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
            uint64_t w = 0;
            std::memcpy(&w, p + i, 8);
            h0 = (h0 ^ w) * 0x100000001b3ULL;
            h1 = ((h1 << 7) | (h1 >> 57)) ^ (w * 0x9e3779b97f4a7c15ULL);
        }
        for (; i < n; ++i) {
            h0 = (h0 ^ p[i]) * 0x100000001b3ULL;
        }
    };
    if (strideBytes == rowBytes) {
        hashSpan(base, rowBytes * static_cast<size_t>(height));
    } else {
        for (int y = 0; y < height; ++y)
            hashSpan(base + static_cast<size_t>(y) * strideBytes, rowBytes);
    }
    return h0 ^ (h1 + 0x9e3779b97f4a7c15ULL + (h0 << 6) + (h0 >> 2));
#endif
}

void RetroGlCanvas::setDirtyScreenGatingEnabled(bool enabled) {
    if (m_dirtyScreenGating == enabled)
        return;
    m_dirtyScreenGating = enabled;
    forceNextUpload(2);
}

void RetroGlCanvas::setOverlayDirty(bool dirty) {
    m_overlayDirty = dirty;
    if (dirty) {
        forceNextUpload(1);
        update();
    }
}

void RetroGlCanvas::forceNextUpload(int frames) {
    m_forceUploadFrames = std::max(m_forceUploadFrames, std::max(1, frames));
    m_hasSliceHash = false;
    m_frameDirty = true;
}

void RetroGlCanvas::resetDirtyStats() {
    m_presentedFrames = 0;
    m_skippedFrames = 0;
    m_hasSliceHash = false;
    m_forceUploadFrames = 2;
}

void RetroGlCanvas::setSlice(CanvasSlice slice) {
    if (m_slice == slice)
        return;
    m_slice = slice;
    forceNextUpload(2);
    update();
}

void RetroGlCanvas::setShaderPreset(ShaderPreset preset) {
    if (m_shader == preset)
        return;
    m_shader = preset;
    forceNextUpload(1);
    update();
}

void RetroGlCanvas::setBackgroundColor(const QColor &color) {
    m_bgColor = color;
    forceNextUpload(1);
    update();
}

void RetroGlCanvas::presentFrame(const std::shared_ptr<const FramePacket> &packet) {
    if (!packet || packet->width <= 0 || packet->height <= 0 || packet->pixels.empty())
        return;

    if (m_dirtyScreenGating) {
        const bool useSlice = (m_slice != CanvasSlice::Full && packet->height >= 2);
        const int halfH = packet->height / 2;
        const int startRow = (useSlice && m_slice == CanvasSlice::BottomHalf) ? halfH : 0;
        const int uploadH = useSlice
                                ? ((m_slice == CanvasSlice::BottomHalf) ? (packet->height - halfH) : halfH)
                                : packet->height;
        const int bpp = (packet->format == FramePixelFormat::Rgb565) ? 2 : 4;
        const size_t rowBytes = static_cast<size_t>(packet->width) * static_cast<size_t>(bpp);
        const size_t strideBytes = (packet->pitchBytes >= static_cast<int>(rowBytes))
                                       ? static_cast<size_t>(packet->pitchBytes)
                                       : rowBytes;
        const size_t requiredBytes = (static_cast<size_t>(startRow) + static_cast<size_t>(uploadH) - 1u) * strideBytes + rowBytes;

        if (packet->pixels.size() >= requiredBytes) {
            const uint8_t *srcBase = packet->pixels.data() + static_cast<size_t>(startRow) * strideBytes;
            const uint64_t hash = computeSliceHash64(srcBase, packet->width, uploadH, bpp, strideBytes);
            if (m_forceUploadFrames == 0 && !m_overlayDirty && m_hasSliceHash &&
                hash == m_lastSliceHash &&
                packet->width == m_lastSliceW &&
                uploadH == m_lastSliceH &&
                packet->format == m_lastSliceFmt) {
                ++m_skippedFrames;
                m_frame = packet; // Keep latest pointer for thumbnails, skip glTexSubImage2D & Wayland commit!
                return;
            }
            m_lastSliceHash = hash;
            m_lastSliceW = packet->width;
            m_lastSliceH = uploadH;
            m_lastSliceFmt = packet->format;
            m_hasSliceHash = true;
            if (m_forceUploadFrames > 0)
                --m_forceUploadFrames;
        }
    }

    ++m_presentedFrames;
    m_frame = packet;
    m_frameDirty = true;
    update();
}

void RetroGlCanvas::presentFrame(const uint8_t *rgba, int width, int height, float displayAspect) {
    if (!rgba || width <= 0 || height <= 0)
        return;
    auto pkt = std::make_shared<FramePacket>();
    pkt->width = width;
    pkt->height = height;
    pkt->aspect = (displayAspect > 0.1f && displayAspect < 6.0f) ? displayAspect : (4.0f / 3.0f);
    pkt->format = FramePixelFormat::Rgba8888;
    pkt->sequence = m_uploadedSeq + 1;
    const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    pkt->pixels.resize(bytes);
    std::memcpy(pkt->pixels.data(), rgba, bytes);
    presentFrame(pkt);
}

void RetroGlCanvas::clearFrame() {
    {
        std::lock_guard<std::mutex> lk(m_stagedMtx);
        m_stagedFrame.reset();
    }
    m_vblankPumpEnabled = false;
    m_frame.reset();
    m_frameDirty = false;
    m_uploadedSeq = 0;
    m_paintedSeq = 0;
    resetDirtyStats();
    update();
}

QImage RetroGlCanvas::captureThumbnail(const QSize &targetSize) const {
    if (!m_frame)
        return {};
    const QImage full = packetToQImage(*m_frame);
    if (full.isNull())
        return {};
    QImage sliceImg;
    if (m_slice == CanvasSlice::TopHalf)
        sliceImg = full.copy(0, 0, full.width(), full.height() / 2);
    else if (m_slice == CanvasSlice::BottomHalf)
        sliceImg = full.copy(0, full.height() / 2, full.width(), full.height() - full.height() / 2);
    else
        sliceImg = full;
    return sliceImg.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

void RetroGlCanvas::initializeGL() {
    initializeOpenGLFunctions();
    m_prog = new QOpenGLShaderProgram(this);
    m_prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertSrc);
    m_prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragSrc);
    m_prog->bindAttributeLocation("aPos", 0);
    m_prog->bindAttributeLocation("aUV", 1);
    m_prog->link();
    m_uTexLoc = m_prog->uniformLocation("uTex");
    m_uSrcSizeLoc = m_prog->uniformLocation("uSrcSize");
    m_uScaleLoc = m_prog->uniformLocation("uScale");
    m_uModeLoc = m_prog->uniformLocation("uMode");
    m_uSwizzleLoc = m_prog->uniformLocation("uSwizzleBGR");
    m_lastTexFilter = -1;

    glGenTextures(1, &m_tex);
    glBindTexture(GL_TEXTURE_2D, m_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void RetroGlCanvas::resizeGL(int, int) {
    forceNextUpload(2);
    update();
}

void RetroGlCanvas::showEvent(QShowEvent *event) {
    QOpenGLWidget::showEvent(event);
    forceNextUpload(2);
}

QRectF RetroGlCanvas::computeTargetRect(int vpW, int vpH) const {
    if (vpW <= 0 || vpH <= 0 || !m_frame || m_frame->width <= 0 || m_frame->height <= 0)
        return QRectF(0, 0, vpW, vpH);

    const int fw = m_frame->width;
    const int fh = m_frame->height;
    const int effH = (m_slice == CanvasSlice::Full) ? fh : std::max(1, fh / 2);
    float aspect = (m_slice == CanvasSlice::Full)
                       ? m_frame->aspect
                       : (static_cast<float>(fw) / static_cast<float>(effH));
    if (aspect <= 0.1f)
        aspect = static_cast<float>(fw) / static_cast<float>(effH);

    if (m_shader == ShaderPreset::IntegerPixel) {
        const int sx = std::max(1, vpW / fw);
        const int sy = std::max(1, vpH / effH);
        const int scale = std::min(sx, sy);
        const double rw = static_cast<double>(fw * scale);
        const double rh = static_cast<double>(effH * scale);
        return QRectF((vpW - rw) * 0.5, (vpH - rh) * 0.5, rw, rh);
    }

    const double vpAspect = static_cast<double>(vpW) / static_cast<double>(vpH);
    double rw = vpW;
    double rh = vpH;
    if (vpAspect > aspect) {
        rw = rh * aspect;
    } else {
        rh = rw / aspect;
    }
    return QRectF((vpW - rw) * 0.5, (vpH - rh) * 0.5, rw, rh);
}

void RetroGlCanvas::paintGL() {
    QElapsedTimer paintClk;
    paintClk.start();

    const qreal dpr = devicePixelRatioF();
    const int vpW = std::max(1, static_cast<int>(std::lround(width() * dpr)));
    const int vpH = std::max(1, static_cast<int>(std::lround(height() * dpr)));

    glViewport(0, 0, vpW, vpH);
    glClearColor(m_bgColor.redF(), m_bgColor.greenF(), m_bgColor.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // Pick up any newly staged packet produced in parallel by the emulation thread (zero-copy handoff!)
    {
        std::shared_ptr<const FramePacket> staged;
        {
            std::lock_guard<std::mutex> lk(m_stagedMtx);
            if (m_stagedFrame && m_stagedFrame != m_frame)
                staged = m_stagedFrame;
        }
        if (staged) {
            m_frame = std::move(staged);
            m_frameDirty = true;
            ++m_presentedFrames;
        }
    }

    const auto pkt = m_frame;
    if (!pkt || !m_prog || !m_prog->isLinked() || m_tex == 0)
        return;

    glBindTexture(GL_TEXTURE_2D, m_tex);

    // Zero-copy NDS/DSi dual-screen slice geometry: upload ONLY the top or bottom half needed by this screen!
    const bool useSlice = (m_slice != CanvasSlice::Full && pkt->height >= 2);
    const int halfH = pkt->height / 2;
    const int startRow = (useSlice && m_slice == CanvasSlice::BottomHalf) ? halfH : 0;
    const int uploadH = useSlice
                            ? ((m_slice == CanvasSlice::BottomHalf) ? (pkt->height - halfH) : halfH)
                            : pkt->height;

    const bool needUpload = m_frameDirty && (pkt->sequence == 0 || pkt->sequence != m_uploadedSeq || m_uploadedSlice != m_slice);
    if (needUpload) {
        const bool is565 = (pkt->format == FramePixelFormat::Rgb565);
        const int bpp = is565 ? 2 : 4;
        const size_t rowBytes = static_cast<size_t>(pkt->width) * static_cast<size_t>(bpp);
        const size_t strideBytes = (pkt->pitchBytes >= static_cast<int>(rowBytes))
                                       ? static_cast<size_t>(pkt->pitchBytes)
                                       : rowBytes;
        const size_t requiredBytes = (static_cast<size_t>(startRow) + static_cast<size_t>(uploadH) - 1u) * strideBytes + rowBytes;

        if (pkt->pixels.size() >= requiredBytes) {
            const uint8_t *srcBase = pkt->pixels.data() + static_cast<size_t>(startRow) * strideBytes;
            const uint8_t *uploadPtr = srcBase;

            // GLES 3.0 GL_UNPACK_ROW_LENGTH (0x0CF2) avoids row-copy when pitch is pixel-aligned;
            // otherwise pack tightly into a persistent scratch buffer (zero per-frame heap alloc!).
            constexpr GLenum kGlUnpackRowLength = 0x0CF2;
            bool usedUnpackRowLen = false;
            if (strideBytes != rowBytes) {
                if ((strideBytes % static_cast<size_t>(bpp)) == 0 && format().majorVersion() >= 3) {
                    glPixelStorei(kGlUnpackRowLength, static_cast<GLint>(strideBytes / static_cast<size_t>(bpp)));
                    usedUnpackRowLen = true;
                } else {
                    m_rowScratch.resize(rowBytes * static_cast<size_t>(uploadH));
                    for (int y = 0; y < uploadH; ++y) {
                        std::memcpy(m_rowScratch.data() + static_cast<size_t>(y) * rowBytes,
                                    srcBase + static_cast<size_t>(y) * strideBytes,
                                    rowBytes);
                    }
                    uploadPtr = m_rowScratch.data();
                }
            }

            const GLint align = is565 ? 2 : 4;
            const GLenum glFmt = is565 ? GL_RGB : GL_RGBA;
            const GLenum glType = is565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE;
            glPixelStorei(GL_UNPACK_ALIGNMENT, align);

            if (m_texW != pkt->width || m_texH != uploadH || m_texFmt != pkt->format) {
                glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(glFmt), pkt->width, uploadH, 0,
                             glFmt, glType, uploadPtr);
                m_texW = pkt->width;
                m_texH = uploadH;
                m_texFmt = pkt->format;
                ++m_texReallocCount;
                // Only query glGetError() on texture allocation (avoid per-frame mesa_glthread sync stall!)
                m_lastGlError = glGetError();
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pkt->width, uploadH,
                                glFmt, glType, uploadPtr);
            }
            ++m_texUploadCount;

            if (usedUnpackRowLen)
                glPixelStorei(kGlUnpackRowLength, 0);
        }
        m_uploadedSeq = pkt->sequence;
        m_uploadedSlice = m_slice;
        m_frameDirty = false;
    }

    // Integer uses GL_NEAREST; SharpBilinear, LCD Grid & CRT use GL_LINEAR (cache to avoid redundant GL calls)
    const GLint filter = (m_shader == ShaderPreset::IntegerPixel) ? GL_NEAREST : GL_LINEAR;
    if (filter != m_lastTexFilter) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        m_lastTexFilter = filter;
    }

    const QRectF targetPx = computeTargetRect(vpW, vpH);
    m_lastDrawRect = QRectF(targetPx.x() / dpr, targetPx.y() / dpr,
                            targetPx.width() / dpr, targetPx.height() / dpr);

    const float x0 = static_cast<float>((targetPx.left() / vpW) * 2.0 - 1.0);
    const float x1 = static_cast<float>((targetPx.right() / vpW) * 2.0 - 1.0);
    const float yTop = static_cast<float>(1.0 - (targetPx.top() / vpH) * 2.0);
    const float yBot = static_cast<float>(1.0 - (targetPx.bottom() / vpH) * 2.0);

    // Since each DS slice is uploaded directly as its own half-height texture, UV spans [0,1] with zero seam bleed!
    const float vTop = 0.0f;
    const float vBot = 1.0f;

    const float verts[16] = {
        x0, yTop, 0.0f, vTop,
        x1, yTop, 1.0f, vTop,
        x0, yBot, 0.0f, vBot,
        x1, yBot, 1.0f, vBot,
    };

    const float effH = std::max(1.0f, static_cast<float>(uploadH));
    const float scaleX = static_cast<float>(targetPx.width()) / std::max(1.0f, static_cast<float>(pkt->width));
    const float scaleY = static_cast<float>(targetPx.height()) / effH;

    m_prog->bind();
    if (m_uTexLoc >= 0) m_prog->setUniformValue(m_uTexLoc, 0);
    if (m_uSrcSizeLoc >= 0) m_prog->setUniformValue(m_uSrcSizeLoc, QVector2D(static_cast<float>(pkt->width), effH));
    if (m_uScaleLoc >= 0) m_prog->setUniformValue(m_uScaleLoc, QVector2D(scaleX, scaleY));
    if (m_uModeLoc >= 0) m_prog->setUniformValue(m_uModeLoc, static_cast<int>(m_shader));
    if (m_uSwizzleLoc >= 0) m_prog->setUniformValue(m_uSwizzleLoc, (pkt->format == FramePixelFormat::Xrgb8888) ? 1 : 0);

    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts + 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);

    m_prog->release();
    glBindTexture(GL_TEXTURE_2D, 0);
    m_paintedSeq = pkt->sequence;
    m_lastPaintMs = static_cast<double>(paintClk.nsecsElapsed()) * 1e-6;
}

void RetroGlCanvas::emitMappedPointer(const QPointF &localPos, bool pressed) {
    if (!m_touchPointerEnabled)
        return;
    const QRectF r = m_lastDrawRect.isValid() ? m_lastDrawRect : QRectF(rect());
    if (r.width() <= 1.0 || r.height() <= 1.0)
        return;
    const double nx = std::clamp((localPos.x() - r.left()) / r.width(), 0.0, 1.0);
    const double ny = std::clamp((localPos.y() - r.top()) / r.height(), 0.0, 1.0);
    const auto rx = static_cast<int16_t>(std::lround((nx * 2.0 - 1.0) * 32767.0));
    const auto ry = static_cast<int16_t>(std::lround((ny * 2.0 - 1.0) * 32767.0));
    Q_EMIT pointerChanged(pressed, rx, ry);
}

void RetroGlCanvas::mousePressEvent(QMouseEvent *event) {
    if (m_touchPointerEnabled) {
        const QPointF pt = event->position();
        if (pt.x() >= width() - 64 && pt.y() <= 64) {
            if (m_cornerTapTimer.isValid() && m_cornerTapTimer.elapsed() <= 420) {
                m_cornerTapTimer.invalidate();
                Q_EMIT cornerQuickMenuRequested();
                event->accept();
                return;
            }
            m_cornerTapTimer.start();
        }
        m_pointerDown = true;
        emitMappedPointer(pt, true);
        event->accept();
        return;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void RetroGlCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (m_touchPointerEnabled && m_pointerDown) {
        emitMappedPointer(event->position(), true);
        event->accept();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void RetroGlCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (m_touchPointerEnabled && m_pointerDown) {
        m_pointerDown = false;
        emitMappedPointer(event->position(), false);
        event->accept();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

} // namespace duoretroid
