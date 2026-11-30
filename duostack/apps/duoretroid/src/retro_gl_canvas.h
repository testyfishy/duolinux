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
#include <vector>

namespace duoretroid {

enum class CanvasSlice {
    Full,
    TopHalf,
    BottomHalf,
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

    // Upload an RGBA8888 frame from LibretroHost (fast texture sub-upload on next paintGL)
    void presentFrame(const uint8_t *rgba, int width, int height, float displayAspect);
    void clearFrame();

    // Capture current frame slice as a crisp scaled QImage (for Save-State Pod thumbnails)
    QImage captureThumbnail(const QSize &targetSize = QSize(240, 160)) const;

    int frameWidth() const { return m_frameW; }
    int frameHeight() const { return m_frameH; }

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

    std::vector<uint8_t> m_frameRgba;
    int m_frameW = 0;
    int m_frameH = 0;
    float m_displayAspect = 4.0f / 3.0f;
    bool m_frameDirty = false;
    bool m_hasFrame = false;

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
