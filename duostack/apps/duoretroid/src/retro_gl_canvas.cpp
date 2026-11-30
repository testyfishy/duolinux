#include "retro_gl_canvas.h"

#include <QMouseEvent>
#include <QSurfaceFormat>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace duoretroid {

namespace {

const char *kVertSrc = R"(
attribute vec2 aPos;
attribute vec2 aUV;
varying vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// Unified zero-overhead Adreno 610 GLES fragment shader:
//   - Zero-cost BGR->RGB swizzle for native XRGB8888 cores (uSwizzleBGR == 1)
//   - Mode 0 (SharpBilinear): true analytic sharp-bilinear (crisp pixels + zero shimmer on 16:9 non-integer scale!)
//   - Mode 1 (IntegerPixel): exact nearest integer pixels
//   - Mode 2 (LcdGrid): subtle retro handheld subpixel LCD grid (GB/GBC/GBA/NDS)
//   - Mode 3 (CrtScanlines): subtle warm CRT scanlines (NES/SNES/Genesis/PS1/Arcade)
const char *kFragSrc = R"(
#ifdef GL_ES
precision highp float;
#endif
uniform sampler2D uTex;
uniform vec2 uSrcSize;
uniform vec2 uScale;
uniform int uMode;
uniform int uSwizzleBGR;
varying vec2 vUV;

vec3 sampleSrc(vec2 uv) {
    vec4 s = texture2D(uTex, uv);
    return (uSwizzleBGR != 0) ? s.bgr : s.rgb;
}

void main() {
    vec2 uv = vUV;
    if (uMode == 0) {
        // True Sharp Bilinear: clamp interpolation strictly to the 1-output-pixel transition band between texels
        vec2 texel = vUV * uSrcSize;
        vec2 texelFloor = floor(texel);
        vec2 f = texel - texelFloor;
        vec2 sharpScale = max(vec2(1.0), floor(uScale));
        vec2 regionRange = 0.5 - 0.5 / sharpScale;
        vec2 centerDist = f - 0.5;
        vec2 fMod = (centerDist - clamp(centerDist, -regionRange, regionRange)) * sharpScale + 0.5;
        uv = (texelFloor + fMod) / uSrcSize;
    }

    vec3 col = sampleSrc(uv);

    if (uMode == 2) {
        vec2 cell = fract(vUV * uSrcSize);
        float gx = smoothstep(0.0, 0.09, cell.x) * smoothstep(1.0, 0.91, cell.x);
        float gy = smoothstep(0.0, 0.09, cell.y) * smoothstep(1.0, 0.91, cell.y);
        col *= mix(0.84, 1.0, gx * gy);
    } else if (uMode == 3) {
        float scan = 0.88 + 0.12 * sin(vUV.y * uSrcSize.y * 6.2831853);
        col *= scan;
    }
    gl_FragColor = vec4(col, 1.0);
}
)";

QImage packetToQImage(const FramePacket &pkt) {
    if (pkt.width <= 0 || pkt.height <= 0 || pkt.pixels.empty())
        return {};
    if (pkt.format == FramePixelFormat::Rgb565) {
        QImage img(pkt.pixels.data(), pkt.width, pkt.height, pkt.width * 2, QImage::Format_RGB16);
        return img.convertToFormat(QImage::Format_RGB888);
    }
    if (pkt.format == FramePixelFormat::Xrgb8888) {
        QImage img(pkt.pixels.data(), pkt.width, pkt.height, pkt.width * 4, QImage::Format_RGB32);
        return img.convertToFormat(QImage::Format_RGB888);
    }
    QImage img(pkt.pixels.data(), pkt.width, pkt.height, pkt.width * 4, QImage::Format_RGBA8888);
    return img.copy();
}

} // namespace

RetroGlCanvas::RetroGlCanvas(QWidget *parent)
    : QOpenGLWidget(parent) {
    // Opaque surface hints KWin Wayland toward lower-overhead compositing / direct scanout
    QSurfaceFormat fmt = format();
    fmt.setAlphaBufferSize(0);
    fmt.setSwapInterval(1);
    setFormat(fmt);

    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::StrongFocus);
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

void RetroGlCanvas::setSlice(CanvasSlice slice) {
    if (m_slice == slice)
        return;
    m_slice = slice;
    update();
}

void RetroGlCanvas::setShaderPreset(ShaderPreset preset) {
    if (m_shader == preset)
        return;
    m_shader = preset;
    update();
}

void RetroGlCanvas::setBackgroundColor(const QColor &color) {
    m_bgColor = color;
    update();
}

void RetroGlCanvas::presentFrame(const std::shared_ptr<const FramePacket> &packet) {
    if (!packet || packet->width <= 0 || packet->height <= 0 || packet->pixels.empty())
        return;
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
    m_frame.reset();
    m_frameDirty = false;
    m_uploadedSeq = 0;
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

    glGenTextures(1, &m_tex);
    glBindTexture(GL_TEXTURE_2D, m_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void RetroGlCanvas::resizeGL(int, int) {
    update();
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

    const auto pkt = m_frame;
    if (!pkt || !m_prog || !m_prog->isLinked() || m_tex == 0)
        return;

    glBindTexture(GL_TEXTURE_2D, m_tex);
    if (m_frameDirty && (pkt->sequence == 0 || pkt->sequence != m_uploadedSeq)) {
        const bool is565 = (pkt->format == FramePixelFormat::Rgb565);
        const GLint align = is565 ? 2 : 4;
        const GLenum glFmt = is565 ? GL_RGB : GL_RGBA;
        const GLenum glType = is565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE;
        glPixelStorei(GL_UNPACK_ALIGNMENT, align);

        if (m_texW != pkt->width || m_texH != pkt->height || m_texFmt != pkt->format) {
            glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(glFmt), pkt->width, pkt->height, 0,
                         glFmt, glType, pkt->pixels.data());
            m_texW = pkt->width;
            m_texH = pkt->height;
            m_texFmt = pkt->format;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pkt->width, pkt->height,
                            glFmt, glType, pkt->pixels.data());
        }
        m_uploadedSeq = pkt->sequence;
        m_frameDirty = false;
    }

    // Integer uses GL_NEAREST; SharpBilinear, LCD Grid & CRT use GL_LINEAR (SharpBilinear sharpens analytically!)
    const GLint filter = (m_shader == ShaderPreset::IntegerPixel) ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

    const QRectF targetPx = computeTargetRect(vpW, vpH);
    m_lastDrawRect = QRectF(targetPx.x() / dpr, targetPx.y() / dpr,
                            targetPx.width() / dpr, targetPx.height() / dpr);

    const float x0 = static_cast<float>((targetPx.left() / vpW) * 2.0 - 1.0);
    const float x1 = static_cast<float>((targetPx.right() / vpW) * 2.0 - 1.0);
    const float yTop = static_cast<float>(1.0 - (targetPx.top() / vpH) * 2.0);
    const float yBot = static_cast<float>(1.0 - (targetPx.bottom() / vpH) * 2.0);

    float vTop = 0.0f;
    float vBot = 1.0f;
    if (m_slice == CanvasSlice::TopHalf) {
        vTop = 0.0f;
        vBot = 0.5f;
    } else if (m_slice == CanvasSlice::BottomHalf) {
        vTop = 0.5f;
        vBot = 1.0f;
    }

    const float verts[16] = {
        x0, yTop, 0.0f, vTop,
        x1, yTop, 1.0f, vTop,
        x0, yBot, 0.0f, vBot,
        x1, yBot, 1.0f, vBot,
    };

    const float effH = (m_slice == CanvasSlice::Full) ? static_cast<float>(pkt->height)
                                                      : std::max(1.0f, static_cast<float>(pkt->height) * 0.5f);
    const float scaleX = static_cast<float>(targetPx.width()) / std::max(1.0f, static_cast<float>(pkt->width));
    const float scaleY = static_cast<float>(targetPx.height()) / effH;

    m_prog->bind();
    m_prog->setUniformValue("uTex", 0);
    m_prog->setUniformValue("uSrcSize", QVector2D(static_cast<float>(pkt->width), static_cast<float>(pkt->height)));
    m_prog->setUniformValue("uScale", QVector2D(scaleX, scaleY));
    m_prog->setUniformValue("uMode", static_cast<int>(m_shader));
    m_prog->setUniformValue("uSwizzleBGR", (pkt->format == FramePixelFormat::Xrgb8888) ? 1 : 0);

    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts + 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);

    m_prog->release();
    glBindTexture(GL_TEXTURE_2D, 0);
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
