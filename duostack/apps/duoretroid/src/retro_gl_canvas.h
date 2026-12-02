#pragma once

#include "retroid_models.h"

#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPointF>
#include <QRectF>

#include <cstdint>
#include <memory>
#include <vector>

namespace duoretroid {

enum class CanvasSlice {
    Full,
    TopHalf,
    BottomHalf,
};

// Native pixel format preserved end-to-end from LibretroHost -> Adreno 610 GLES 3.2 (zero CPU swizzle!).
enum class FramePixelFormat : uint8_t {
    Rgb565 = 0,     // Uploaded natively via GL_RGB / GL_UNSIGNED_SHORT_5_6_5 (2 Bpp — 2x less bandwidth!)
    Xrgb8888 = 1,   // Uploaded as GL_RGBA / GL_UNSIGNED_BYTE with zero-cost GPU fragment shader .bgr swizzle!
    Rgba8888 = 2,   // Direct GL_RGBA / GL_UNSIGNED_BYTE (no swizzle)
};

struct FramePacket {
    std::vector<uint8_t> pixels; // Packed rows (width * bpp * height) or pitchBytes * height
    int width = 0;
    int height = 0;
    int pitchBytes = 0; // 0 = tightly packed (width * bpp)
    float aspect = 4.0f / 3.0f;
    FramePixelFormat format = FramePixelFormat::Rgba8888;
    bool dualScreen = false;
    uint64_t sequence = 0;
};

class RetroGlCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit RetroGlCanvas(QWidget *parent = nullptr);
    ~RetroGlCanvas() override;

    void setSlice(CanvasSlice slice);
    CanvasSlice slice() const { return m_slice; }

    void setShaderPreset(ShaderPreset preset);
    ShaderPreset shaderPreset() const { return m_shader; }

    void setBackgroundColor(const QColor &color);
    void setEnableTouchPointer(bool enabled) { m_touchPointerEnabled = enabled; }

    // Zero-copy shared frame packet handoff (DSI-1 & DP-1 share one immutable packet with 0 memcpy!)
    void presentFrame(const std::shared_ptr<const FramePacket> &packet);
    // Legacy convenience wrapper (wraps RGBA8888 directly)
    void presentFrame(const uint8_t *rgba, int width, int height, float displayAspect);
    void clearFrame();

    // Capture current frame slice as a crisp scaled QImage (for Save-State Pod thumbnails)
    QImage captureThumbnail(const QSize &targetSize = QSize(240, 160)) const;

    int frameWidth() const { return m_frame ? m_frame->width : 0; }
    int frameHeight() const { return m_frame ? m_frame->height : 0; }
    int texWidth() const { return m_texW; }
    int texHeight() const { return m_texH; }
    FramePixelFormat texFormat() const { return m_texFmt; }
    uint64_t texReallocCount() const { return m_texReallocCount; }
    uint64_t texUploadCount() const { return m_texUploadCount; }
    GLenum lastGlError() const { return m_lastGlError; }
    double lastPaintMs() const { return m_lastPaintMs; }

Q_SIGNALS:
    // Mapped 1:1 to Libretro RETRO_DEVICE_POINTER coordinates (-32767..+32767)
    void pointerChanged(bool pressed, int16_t rx, int16_t ry);
    // Double-tap in top-right 64x64 corner opens DS Quick Menu overlay
    void cornerQuickMenuRequested();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QOpenGLShaderProgram *m_prog = nullptr;
    GLuint m_tex = 0;
    int m_texW = 0;
    int m_texH = 0;
    FramePixelFormat m_texFmt = FramePixelFormat::Rgba8888;

    std::shared_ptr<const FramePacket> m_frame;
    uint64_t m_uploadedSeq = 0;
    CanvasSlice m_uploadedSlice = CanvasSlice::Full;
    bool m_frameDirty = false;
    uint64_t m_texReallocCount = 0;
    uint64_t m_texUploadCount = 0;
    GLenum m_lastGlError = GL_NO_ERROR;
    std::vector<uint8_t> m_rowScratch;
    double m_lastPaintMs = 0.0;

    CanvasSlice m_slice = CanvasSlice::Full;
    ShaderPreset m_shader = ShaderPreset::SharpBilinear;
    QColor m_bgColor = QColor(20, 24, 33);
    QRectF m_lastDrawRect;

    bool m_touchPointerEnabled = false;
    bool m_pointerDown = false;
    QElapsedTimer m_cornerTapTimer;

    QRectF computeTargetRect(int vpW, int vpH) const;
    void emitMappedPointer(const QPointF &localPos, bool pressed);
};

} // namespace duoretroid
