#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-jvm-runtime.sh
# Reproducible installer/builder for DuoSteam's Native ARM64 JVM / libGDX / LWJGL2 Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Installs:
#   - OpenJDK 21 JRE/JDK (HotSpot C1+C2 JIT, native aarch64)
#   - /opt/duosteam/arm64-jvm/duosteam-jvm-bootstrap.jar
#   - /opt/duosteam/arm64-jvm/natives/
#       liblwjgl64.so (+ liblwjgl.so)                -- LWJGL 2.9.2 aarch64 + DUOSTEAM_WM_CLASS + DUOSTEAM_INTERNAL_RES GL blit scaler
#       libgdx64.so (+ libgdx.so)                    -- libGDX 1.9.5 aarch64 (-O3)
#       libgdx-freetype64.so (+ libgdx-freetype.so)  -- libGDX 1.9.5 FreeType 2.6.2 aarch64
#       libgdx-controllers-desktop64.so (+ .so)      -- libGDX 1.9.5 OIS controller aarch64
#       libopenal64.so (+ libopenal.so)              -- symlink to system libopenal.so.1 (OpenAL Soft aarch64)
#       libsteamworks4j.so (+ libsteamworks4j64.so)  -- graceful offline ARM64 JNI stub (zero UnsatisfiedLinkError)
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-jvm}"
NAT_DIR="${OUT_DIR}/natives"
BUILD_DIR="${BUILD_DIR:-/tmp/duosteam-arm64-jvm-build}"
STEAMWORKS_REF_JAR="${STEAMWORKS_REF_JAR:-/home/duo/DuoLibrary/Games/Steam/Slay the Spire/desktop-1.0.jar}"
ARCH_FLAGS="-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -fPIC"
JOBS="$(nproc 2>/dev/null || echo 4)"

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: Please run as root (installs apt build deps and writes ${OUT_DIR})." >&2
    exit 1
fi

echo "[1/7] Installing Debian Trixie ARM64 OpenJDK 21 + X11/OpenGL/OpenAL build deps..."
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y --no-install-recommends \
    openjdk-21-jdk libopenal1 libopenal-dev \
    libx11-dev libxrandr-dev libxxf86vm-dev libxcursor-dev libgl-dev libglu1-mesa-dev \
    gcc g++ git curl unzip python3

JAVA_HOME="/usr/lib/jvm/java-21-openjdk-arm64"
mkdir -p "$NAT_DIR" "$BUILD_DIR/obj" "$BUILD_DIR/lwjgl-jni-headers" "$BUILD_DIR/lwjgl-javac"
cd "$BUILD_DIR"

echo "[2/7] Fetching upstream LWJGL 2.9.2 & libGDX 1.9.5 JNI sources..."
if [ ! -f lwjgl-source-2.9.2.zip ]; then
    curl -fSL -o lwjgl-source-2.9.2.zip \
        "https://downloads.sourceforge.net/project/java-game-lib/Official%20Releases/LWJGL%202.9.2/lwjgl-source-2.9.2.zip"
fi
rm -rf lwjgl-2.9.2 && mkdir -p lwjgl-2.9.2
unzip -q lwjgl-source-2.9.2.zip -d lwjgl-2.9.2

if [ ! -d libgdx-1.9.5 ]; then
    git clone --depth 1 --branch 1.9.5 --filter=blob:none --sparse \
        https://github.com/libgdx/libgdx.git libgdx-1.9.5
    (cd libgdx-1.9.5 && git sparse-checkout set gdx/jni extensions/gdx-freetype/jni extensions/gdx-controllers/gdx-controllers-desktop/jni)
fi

echo "[3/7] Generating LWJGL 2.9.2 JNI headers & patching WM_CLASS + GL blit scaler..."
LW="$BUILD_DIR/lwjgl-2.9.2/src/native"
cd "$BUILD_DIR/lwjgl-2.9.2"
JAVA_FILES=(
    src/java/org/lwjgl/BufferUtils.java
    src/java/org/lwjgl/DefaultSysImplementation.java
    src/java/org/lwjgl/LinuxSysImplementation.java
    src/java/org/lwjgl/input/Cursor.java
    src/java/org/lwjgl/openal/AL.java
    src/java/org/lwjgl/opencl/CL.java
    src/java/org/lwjgl/opencl/CallbackUtil.java
    src/java/org/lwjgl/opengl/AWTSurfaceLock.java
    src/java/org/lwjgl/opengl/CallbackUtil.java
    src/java/org/lwjgl/opengl/GLContext.java
    src/java/org/lwjgl/opengl/LinuxAWTGLCanvasPeerInfo.java
    src/java/org/lwjgl/opengl/LinuxCanvasImplementation.java
    src/java/org/lwjgl/opengl/LinuxContextImplementation.java
    src/java/org/lwjgl/opengl/LinuxDisplay.java
    src/java/org/lwjgl/opengl/LinuxDisplayPeerInfo.java
    src/java/org/lwjgl/opengl/LinuxEvent.java
    src/java/org/lwjgl/opengl/LinuxKeyboard.java
    src/java/org/lwjgl/opengl/LinuxMouse.java
    src/java/org/lwjgl/opengl/LinuxPbufferPeerInfo.java
    src/java/org/lwjgl/opengl/LinuxPeerInfo.java
    src/java/org/lwjgl/opengl/NVPresentVideoUtil.java
    src/java/org/lwjgl/opengl/NVVideoCaptureUtil.java
    src/java/org/lwjgl/opengl/Pbuffer.java
)
CP_EXTRA=()
[ -f "$STEAMWORKS_REF_JAR" ] && CP_EXTRA=(-cp "$STEAMWORKS_REF_JAR")
javac --release 8 -Xlint:none "${CP_EXTRA[@]}" \
    -sourcepath "src/java:src/generated" \
    -d "$BUILD_DIR/lwjgl-javac" \
    -h "$BUILD_DIR/lwjgl-jni-headers" \
    "${JAVA_FILES[@]}"

python3 - "$BUILD_DIR/lwjgl-2.9.2/src/java" "$BUILD_DIR/lwjgl-jni-headers" <<'PY'
import pathlib, re, sys
root, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
for rel, prefix in [
    ("org/lwjgl/LinuxSysImplementation.java", "org_lwjgl_LinuxSysImplementation"),
    ("org/lwjgl/opengl/Pbuffer.java", "org_lwjgl_opengl_Pbuffer"),
    ("org/lwjgl/input/Cursor.java", "org_lwjgl_input_Cursor"),
]:
    txt = (root / rel).read_text(encoding="utf-8", errors="ignore")
    lines = ["#include <jni.h>", f"#ifndef _Included_{prefix}", f"#define _Included_{prefix}"]
    for m in re.finditer(r"static\s+final\s+(?:int|long)\s+(\w+)\s*=\s*([^;]+);", txt):
        name, val = m.group(1), m.group(2).strip()
        if re.fullmatch(r"[0-9xXa-fA-FLl\s<>|&+-]+", val):
            lines.append(f"#define {prefix}_{name} ({val})")
    lines.append("#endif")
    (out / f"{prefix}.h").write_text("\n".join(lines) + "\n")
PY

cat > "$LW/linux/opengl/duosteam_scaler.h" <<'EOF'
#ifndef DUOSTEAM_SCALER_H
#define DUOSTEAM_SCALER_H
#include <X11/Xlib.h>

void duosteam_scaler_init_env(void);
int  duosteam_scaler_active(void);
int  duosteam_scaler_int_w(void);
int  duosteam_scaler_int_h(void);
void duosteam_scaler_note_real_size(int w, int h);
int  duosteam_scaler_scale_x(int x);
int  duosteam_scaler_scale_y(int y);
int  duosteam_scaler_unscale_x(int x);
int  duosteam_scaler_unscale_y(int y);
void duosteam_scaler_pre_swap(Display *disp, unsigned long drawable);

#endif
EOF

cat > "$LW/linux/opengl/duosteam_scaler.c" <<'EOF'
#include "duosteam_scaler.h"
#include "extgl.h"
#include <stdio.h>
#include <stdlib.h>

#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_SCISSOR_TEST
#define GL_SCISSOR_TEST 0x0C11
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#ifndef GL_NEAREST
#define GL_NEAREST 0x2600
#endif
#ifndef GL_LINEAR
#define GL_LINEAR 0x2601
#endif

typedef void (APIENTRY *PFN_glGenFramebuffers)(GLsizei, GLuint *);
typedef void (APIENTRY *PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glGenRenderbuffers)(GLsizei, GLuint *);
typedef void (APIENTRY *PFN_glBindRenderbuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (APIENTRY *PFN_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
typedef void (APIENTRY *PFN_glBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef void (APIENTRY *PFN_glGetIntegerv)(GLenum, GLint *);
typedef GLboolean (APIENTRY *PFN_glIsEnabled)(GLenum);
typedef void (APIENTRY *PFN_glDisable)(GLenum);
typedef void (APIENTRY *PFN_glEnable)(GLenum);

static int g_inited = 0, g_int_w = 0, g_int_h = 0, g_real_w = 0, g_real_h = 0;
static int g_gl_inited = 0, g_fbo_w = 0, g_fbo_h = 0;
static GLuint g_fbo = 0, g_rbo = 0;
static PFN_glGenFramebuffers p_glGenFramebuffers = NULL;
static PFN_glBindFramebuffer p_glBindFramebuffer = NULL;
static PFN_glGenRenderbuffers p_glGenRenderbuffers = NULL;
static PFN_glBindRenderbuffer p_glBindRenderbuffer = NULL;
static PFN_glRenderbufferStorage p_glRenderbufferStorage = NULL;
static PFN_glFramebufferRenderbuffer p_glFramebufferRenderbuffer = NULL;
static PFN_glBlitFramebuffer p_glBlitFramebuffer = NULL;
static PFN_glGetIntegerv p_glGetIntegerv = NULL;
static PFN_glIsEnabled p_glIsEnabled = NULL;
static PFN_glDisable p_glDisable = NULL;
static PFN_glEnable p_glEnable = NULL;

void duosteam_scaler_init_env(void) {
    if (g_inited) return;
    g_inited = 1;
    const char *env = getenv("DUOSTEAM_INTERNAL_RES");
    if (env && env[0]) {
        int w = 0, h = 0;
        if (sscanf(env, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 200) {
            g_int_w = w;
            g_int_h = h;
        }
    }
}

int duosteam_scaler_active(void) { duosteam_scaler_init_env(); return (g_int_w > 0 && g_int_h > 0); }
int duosteam_scaler_int_w(void)  { duosteam_scaler_init_env(); return g_int_w; }
int duosteam_scaler_int_h(void)  { duosteam_scaler_init_env(); return g_int_h; }
void duosteam_scaler_note_real_size(int w, int h) { if (w > 0 && h > 0) { g_real_w = w; g_real_h = h; } }
int duosteam_scaler_scale_x(int x) {
    if (!duosteam_scaler_active() || g_real_w <= 0 || g_real_w == g_int_w) return x;
    return (int)((long long)x * g_int_w / g_real_w);
}
int duosteam_scaler_scale_y(int y) {
    if (!duosteam_scaler_active() || g_real_h <= 0 || g_real_h == g_int_h) return y;
    return (int)((long long)y * g_int_h / g_real_h);
}
int duosteam_scaler_unscale_x(int x) {
    if (!duosteam_scaler_active() || g_real_w <= 0 || g_real_w == g_int_w || x <= 0) return x;
    return (int)(((long long)x * g_real_w + g_int_w - 1) / g_int_w);
}
int duosteam_scaler_unscale_y(int y) {
    if (!duosteam_scaler_active() || g_real_h <= 0 || g_real_h == g_int_h || y <= 0) return y;
    return (int)(((long long)y * g_real_h + g_int_h - 1) / g_int_h);
}

static void init_gl_funcs(void) {
    if (g_gl_inited) return;
    g_gl_inited = 1;
    p_glGenFramebuffers = (PFN_glGenFramebuffers)extgl_GetProcAddress("glGenFramebuffers");
    p_glBindFramebuffer = (PFN_glBindFramebuffer)extgl_GetProcAddress("glBindFramebuffer");
    p_glGenRenderbuffers = (PFN_glGenRenderbuffers)extgl_GetProcAddress("glGenRenderbuffers");
    p_glBindRenderbuffer = (PFN_glBindRenderbuffer)extgl_GetProcAddress("glBindRenderbuffer");
    p_glRenderbufferStorage = (PFN_glRenderbufferStorage)extgl_GetProcAddress("glRenderbufferStorage");
    p_glFramebufferRenderbuffer = (PFN_glFramebufferRenderbuffer)extgl_GetProcAddress("glFramebufferRenderbuffer");
    p_glBlitFramebuffer = (PFN_glBlitFramebuffer)extgl_GetProcAddress("glBlitFramebuffer");
    p_glGetIntegerv = (PFN_glGetIntegerv)extgl_GetProcAddress("glGetIntegerv");
    p_glIsEnabled = (PFN_glIsEnabled)extgl_GetProcAddress("glIsEnabled");
    p_glDisable = (PFN_glDisable)extgl_GetProcAddress("glDisable");
    p_glEnable = (PFN_glEnable)extgl_GetProcAddress("glEnable");
}

void duosteam_scaler_pre_swap(Display *disp, unsigned long drawable) {
    if (!duosteam_scaler_active()) return;
    unsigned int rw = 0, rh = 0, bw = 0, depth = 0;
    Window root = 0;
    int rx = 0, ry = 0;
    if (g_real_w <= 0 || g_real_h <= 0) {
        if (XGetGeometry(disp, (Drawable)drawable, &root, &rx, &ry, &rw, &rh, &bw, &depth)) {
            g_real_w = (int)rw;
            g_real_h = (int)rh;
        }
    }
    if (g_real_w <= g_int_w && g_real_h <= g_int_h) return;

    init_gl_funcs();
    if (!p_glGenFramebuffers || !p_glBindFramebuffer || !p_glGenRenderbuffers ||
        !p_glBindRenderbuffer || !p_glRenderbufferStorage || !p_glFramebufferRenderbuffer ||
        !p_glBlitFramebuffer || !p_glGetIntegerv || !p_glIsEnabled || !p_glDisable || !p_glEnable) {
        return;
    }

    GLint prev_read = 0, prev_draw = 0;
    p_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read);
    p_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw);
    GLboolean scissor_on = p_glIsEnabled(GL_SCISSOR_TEST);
    if (scissor_on) p_glDisable(GL_SCISSOR_TEST);

    if (g_fbo == 0 || g_fbo_w != g_int_w || g_fbo_h != g_int_h) {
        if (g_fbo == 0) p_glGenFramebuffers(1, &g_fbo);
        if (g_rbo == 0) p_glGenRenderbuffers(1, &g_rbo);
        p_glBindRenderbuffer(GL_RENDERBUFFER, g_rbo);
        p_glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, g_int_w, g_int_h);
        p_glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
        p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_rbo);
        g_fbo_w = g_int_w;
        g_fbo_h = g_int_h;
    }

    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fbo);
    p_glBlitFramebuffer(0, 0, g_int_w, g_int_h, 0, 0, g_int_w, g_int_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    p_glBlitFramebuffer(0, 0, g_int_w, g_int_h, 0, 0, g_real_w, g_real_h, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prev_read);
    p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prev_draw);
    if (scissor_on) p_glEnable(GL_SCISSOR_TEST);
}
EOF

python3 - "$LW" <<'PY'
import pathlib, sys
lw = pathlib.Path(sys.argv[1])

p = lw / "linux/opengl/org_lwjgl_opengl_Display.c"
t = p.read_text(encoding="utf-8")
if "duosteam_scaler.h" not in t:
    t = '#include "duosteam_scaler.h"\n' + t
    t = t.replace(
        'hint->res_class = (char *)(intptr_t)wm_class;',
        'const char *duo_wm_class = getenv("DUOSTEAM_WM_CLASS");\n\thint->res_class = (duo_wm_class && duo_wm_class[0]) ? (char *)duo_wm_class : (char *)(intptr_t)wm_class;',
        1
    )
    t = t.replace(
        "\tXGetWindowAttributes(disp, win, &win_attribs);\n\n\treturn win_attribs.width;",
        "\tXGetWindowAttributes(disp, win, &win_attribs);\n\tduosteam_scaler_note_real_size(win_attribs.width, win_attribs.height);\n\tif (duosteam_scaler_active() && win_attribs.width > duosteam_scaler_int_w()) return duosteam_scaler_int_w();\n\treturn win_attribs.width;"
    )
    t = t.replace(
        "\tXGetWindowAttributes(disp, win, &win_attribs);\n\n\treturn win_attribs.height;",
        "\tXGetWindowAttributes(disp, win, &win_attribs);\n\tduosteam_scaler_note_real_size(win_attribs.width, win_attribs.height);\n\tif (duosteam_scaler_active() && win_attribs.height > duosteam_scaler_int_h()) return duosteam_scaler_int_h();\n\treturn win_attribs.height;"
    )
    p.write_text(t, encoding="utf-8")

p = lw / "linux/opengl/org_lwjgl_opengl_LinuxContextImplementation.c"
t = p.read_text(encoding="utf-8")
if "duosteam_scaler.h" not in t:
    t = '#include "duosteam_scaler.h"\n' + t
    t = t.replace(
        "\tlwjgl_glXSwapBuffers(peer_info->display, peer_info->drawable);",
        "\tduosteam_scaler_pre_swap(peer_info->display, peer_info->drawable);\n\tlwjgl_glXSwapBuffers(peer_info->display, peer_info->drawable);",
        1
    )
    p.write_text(t, encoding="utf-8")

p = lw / "linux/org_lwjgl_opengl_LinuxMouse.c"
t = p.read_text(encoding="utf-8")
if "duosteam_scaler.h" not in t:
    t = '#include "opengl/duosteam_scaler.h"\n' + t
    t = t.replace(
        "\tgetWindowAttributes(display_ptr, window_ptr, &window_attributes);\n\treturn window_attributes.height;",
        "\tgetWindowAttributes(display_ptr, window_ptr, &window_attributes);\n\tduosteam_scaler_note_real_size(window_attributes.width, window_attributes.height);\n\tif (duosteam_scaler_active() && window_attributes.height > duosteam_scaler_int_h()) return duosteam_scaler_int_h();\n\treturn window_attributes.height;"
    )
    t = t.replace(
        "\tgetWindowAttributes(display_ptr, window_ptr, &window_attributes);\n\treturn window_attributes.width;",
        "\tgetWindowAttributes(display_ptr, window_ptr, &window_attributes);\n\tduosteam_scaler_note_real_size(window_attributes.width, window_attributes.height);\n\tif (duosteam_scaler_active() && window_attributes.width > duosteam_scaler_int_w()) return duosteam_scaler_int_w();\n\treturn window_attributes.width;"
    )
    t = t.replace(
        "\tXWarpPointer(disp, None, win, 0, 0, 0, 0, x, y);",
        "\tXWindowAttributes attr;\n\tif (duosteam_scaler_active() && XGetWindowAttributes(disp, win, &attr)) duosteam_scaler_note_real_size(attr.width, attr.height);\n\tXWarpPointer(disp, None, win, 0, 0, 0, 0, duosteam_scaler_unscale_x(x), duosteam_scaler_unscale_y(y));"
    )
    t = t.replace(
        "\tresult[2] = win_x;\n\tresult[3] = win_y;",
        "\tresult[2] = duosteam_scaler_scale_x(win_x);\n\tresult[3] = duosteam_scaler_scale_y(win_y);"
    )
    p.write_text(t, encoding="utf-8")

p = lw / "linux/org_lwjgl_opengl_LinuxEvent.c"
t = p.read_text(encoding="utf-8")
if "duosteam_scaler.h" not in t:
    t = '#include "opengl/duosteam_scaler.h"\n' + t
    t = t.replace("\treturn event->xbutton.x;", "\treturn duosteam_scaler_scale_x(event->xbutton.x);")
    t = t.replace("\treturn event->xbutton.y;", "\treturn duosteam_scaler_scale_y(event->xbutton.y);")
    p.write_text(t, encoding="utf-8")
PY

echo "[4/7] Compiling liblwjgl64.so..."
rm -rf "$BUILD_DIR/obj/lwjgl" && mkdir -p "$BUILD_DIR/obj/lwjgl"
find "$LW/common" "$LW/common/opengl" "$LW/generated/openal" "$LW/generated/opencl" \
     "$LW/generated/opengl" "$LW/linux" "$LW/linux/opengl" -maxdepth 1 -name '*.c' | sort | \
xargs -P"$JOBS" -I{} bash -c '
    src="$1"
    base=$(echo "$src" | sed "s|.*/src/native/||; s|/|_|g; s|\.c$|.o|")
    gcc '"$ARCH_FLAGS"' -std=c99 -pthread -w \
        -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration -Wno-error=int-conversion \
        -I"'"$JAVA_HOME"'/include" -I"'"$JAVA_HOME"'/include/linux" \
        -I"'"$BUILD_DIR"'/lwjgl-jni-headers" \
        -I"'"$LW"'/common" -I"'"$LW"'/common/opengl" \
        -I"'"$LW"'/linux" -I"'"$LW"'/linux/opengl" \
        -c "$src" -o "'"$BUILD_DIR"'/obj/lwjgl/$base"
' _ {}
gcc -shared -O3 -Wl,--version-script="$LW/linux/lwjgl.map" \
    "$BUILD_DIR"/obj/lwjgl/*.o \
    -lm -lX11 -lXext -lXcursor -lXrandr -lXxf86vm -lpthread \
    -L"$JAVA_HOME/lib" -Wl,-rpath,"$JAVA_HOME/lib" -ljawt \
    -o "$NAT_DIR/liblwjgl64.so"
strip --strip-unneeded "$NAT_DIR/liblwjgl64.so"
ln -sf liblwjgl64.so "$NAT_DIR/liblwjgl.so"

echo "[5/7] Compiling libgdx64.so, libgdx-freetype64.so, libgdx-controllers-desktop64.so..."
GDX="$BUILD_DIR/libgdx-1.9.5/gdx/jni"
rm -rf "$BUILD_DIR/obj/gdx" && mkdir -p "$BUILD_DIR/obj/gdx"
find "$GDX" -name '*.c' ! -name 'memcpy_wrap.c' ! -path '*/android/*' ! -path '*/iosgl/*' | sort | xargs -P"$JOBS" -I{} bash -c '
    src="$1"; base=$(echo "$src" | sed "s|.*/gdx/jni/||; s|/|_|g; s|\.c$|.o|")
    gcc '"$ARCH_FLAGS"' -w -I"'"$JAVA_HOME"'/include" -I"'"$JAVA_HOME"'/include/linux" -I"'"$GDX"'" -c "$src" -o "'"$BUILD_DIR"'/obj/gdx/$base"
' _ {}
find "$GDX" -name '*.cpp' ! -path '*/android/*' ! -path '*/iosgl/*' | sort | xargs -P"$JOBS" -I{} bash -c '
    src="$1"; base=$(echo "$src" | sed "s|.*/gdx/jni/||; s|/|_|g; s|\.cpp$|.o|")
    g++ '"$ARCH_FLAGS"' -w -I"'"$JAVA_HOME"'/include" -I"'"$JAVA_HOME"'/include/linux" -I"'"$GDX"'" -c "$src" -o "'"$BUILD_DIR"'/obj/gdx/$base"
' _ {}
g++ -shared -O3 "$BUILD_DIR"/obj/gdx/*.o -lm -o "$NAT_DIR/libgdx64.so"
strip --strip-unneeded "$NAT_DIR/libgdx64.so"
ln -sf libgdx64.so "$NAT_DIR/libgdx.so"

FT="$BUILD_DIR/libgdx-1.9.5/extensions/gdx-freetype/jni"
rm -rf "$BUILD_DIR/obj/ft" && mkdir -p "$BUILD_DIR/obj/ft"
grep -oE 'freetype-2\.6\.2/[^"]+\.c' "$FT/build-linux64.xml" | sort -u | \
while read -r r; do [ -f "$FT/$r" ] && echo "$r"; done | xargs -P"$JOBS" -I{} bash -c '
    rel="$1"; base=$(echo "$rel" | sed "s|/|_|g; s|\.c$|.o|")
    gcc '"$ARCH_FLAGS"' -std=c99 -DFT2_BUILD_LIBRARY -w -I"'"$FT"'/freetype-2.6.2/include" -I"'"$FT"'" -c "'"$FT"'/$rel" -o "'"$BUILD_DIR"'/obj/ft/$base"
' _ {}
g++ $ARCH_FLAGS -w -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" -I"$FT/freetype-2.6.2/include" -I"$FT" \
    -c "$FT/com.badlogic.gdx.graphics.g2d.freetype.FreeType.cpp" -o "$BUILD_DIR/obj/ft/FreeType.o"
g++ -shared -O3 "$BUILD_DIR"/obj/ft/*.o -lm -o "$NAT_DIR/libgdx-freetype64.so"
strip --strip-unneeded "$NAT_DIR/libgdx-freetype64.so"
ln -sf libgdx-freetype64.so "$NAT_DIR/libgdx-freetype.so"

CTL="$BUILD_DIR/libgdx-1.9.5/extensions/gdx-controllers/gdx-controllers-desktop/jni"
rm -rf "$BUILD_DIR/obj/ctl" && mkdir -p "$BUILD_DIR/obj/ctl"
(find "$CTL" -maxdepth 1 -name '*.cpp'; find "$CTL/ois-v1-4svn/src" -maxdepth 1 -name '*.cpp'; find "$CTL/ois-v1-4svn/src/linux" -maxdepth 1 -name '*.cpp') | \
xargs -P"$JOBS" -I{} bash -c '
    src="$1"; base=$(echo "$src" | sed "s|.*/jni/||; s|/|_|g; s|\.cpp$|.o|")
    g++ '"$ARCH_FLAGS"' -w -include unistd.h -I"'"$JAVA_HOME"'/include" -I"'"$JAVA_HOME"'/include/linux" -I"'"$CTL"'" -I"'"$CTL"'/ois-v1-4svn/includes" -c "$src" -o "'"$BUILD_DIR"'/obj/ctl/$base"
' _ {}
g++ -shared -O3 "$BUILD_DIR"/obj/ctl/*.o -lX11 -o "$NAT_DIR/libgdx-controllers-desktop64.so"
strip --strip-unneeded "$NAT_DIR/libgdx-controllers-desktop64.so"
ln -sf libgdx-controllers-desktop64.so "$NAT_DIR/libgdx-controllers-desktop.so"

ln -sf /usr/lib/aarch64-linux-gnu/libopenal.so.1 "$NAT_DIR/libopenal64.so"
ln -sf /usr/lib/aarch64-linux-gnu/libopenal.so.1 "$NAT_DIR/libopenal.so"

echo "[6/7] Building offline ARM64 libsteamworks4j.so stub..."
if [ -f "$STEAMWORKS_REF_JAR" ]; then
    python3 - "$STEAMWORKS_REF_JAR" "$BUILD_DIR/steamworks4j_stub.c" <<'PY'
import collections, re, subprocess, sys, zipfile
jar_path, out_c = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(jar_path) as z:
    classes = sorted(n[:-6].replace("/", ".") for n in z.namelist()
                     if n.startswith("com/codedisaster/steamworks/") and n.endswith(".class"))
out = subprocess.check_output(["javap", "-cp", jar_path, "-p", "-s"] + classes, text=True)
def esc(s): return s.replace("_", "_1").replace(";", "_2").replace("[", "_3")
def ret_tv(d):
    r = d.split(")")[1]
    return {"V":("void",""),"Z":("jboolean","return JNI_FALSE;"),"B":("jbyte","return 0;"),
            "C":("jchar","return 0;"),"S":("jshort","return 0;"),"I":("jint","return 0;"),
            "J":("jlong","return 0;"),"F":("jfloat","return 0.0f;"),"D":("jdouble","return 0.0;"),
            "Ljava/lang/String;":("jstring",'return (*e)->NewStringUTF(e, "");')}.get(r, ("jobject","return NULL;"))
def parse_p(d):
    p, res, i = d[1:d.index(")")], [], 0
    while i < len(p):
        a = ""
        while i < len(p) and p[i] == "[": a += "["; i += 1
        if p[i] == "L": end = p.index(";", i); res.append(a + p[i:end+1]); i = end + 1
        else: res.append(a + p[i]); i += 1
    return res
def ct(t):
    if t.startswith("["):
        return {"[B":"jbyteArray","[I":"jintArray","[J":"jlongArray","[F":"jfloatArray","[Z":"jbooleanArray"}.get(t,"jobjectArray")
    return {"Z":"jboolean","B":"jbyte","C":"jchar","S":"jshort","I":"jint","J":"jlong","F":"jfloat","D":"jdouble","Ljava/lang/String;":"jstring"}.get(t,"jobject")
cur, methods, lines = None, [], out.splitlines()
for idx, ln in enumerate(lines):
    m = re.match(r"^(?:public |protected |private )?(?:abstract |final )?(?:class|interface|enum) (com\.codedisaster\.steamworks\.\S+)", ln)
    if m: cur = m.group(1); continue
    if cur and " native " in ln:
        nm = re.search(r"(\w+)\(", ln)
        if nm and idx + 1 < len(lines):
            sm = re.search(r"descriptor:\s*(\S+)", lines[idx+1])
            if sm: methods.append((cur, nm.group(1), " static " in ln, sm.group(1)))
cnt = collections.Counter((c, n) for c, n, _, _ in methods)
c_lines = ["#include <jni.h>", "#include <stddef.h>"]
for cls, name, is_s, desc in methods:
    rt, rv = ret_tv(desc)
    ps = parse_p(desc)
    sym = f"Java_{esc(cls.replace('.', '/')).replace('/', '_')}_{esc(name)}"
    if cnt[(cls, name)] > 1: sym += "__" + esc(desc[1:desc.index(")")].replace("/", "_"))
    cp = ["JNIEnv *e", "jclass _c" if is_s else "jobject _o"] + [f"{ct(t)} _p{i}" for i, t in enumerate(ps)]
    un = "(void)e; " + ("(void)_c;" if is_s else "(void)_o;") + "".join(f" (void)_p{i};" for i in range(len(ps)))
    if name == "createCallback" and rt == "jlong": rv = "return 1;"
    c_lines.append(f"JNIEXPORT {rt} JNICALL {sym}({', '.join(cp)}) {{ {un} {rv} }}")
open(out_c, "w").write("\n".join(c_lines) + "\n")
PY
else
    cat > "$BUILD_DIR/steamworks4j_stub.c" <<'EOF'
#include <jni.h>
JNIEXPORT jboolean JNICALL Java_com_codedisaster_steamworks_SteamAPI_nativeInit(JNIEnv *e, jclass c) { (void)e; (void)c; return JNI_FALSE; }
JNIEXPORT jboolean JNICALL Java_com_codedisaster_steamworks_SteamAPI_nativeRestartAppIfNecessary(JNIEnv *e, jclass c, jint id) { (void)e; (void)c; (void)id; return JNI_FALSE; }
JNIEXPORT void JNICALL Java_com_codedisaster_steamworks_SteamAPI_nativeShutdown(JNIEnv *e, jclass c) { (void)e; (void)c; }
JNIEXPORT void JNICALL Java_com_codedisaster_steamworks_SteamAPI_runCallbacks(JNIEnv *e, jclass c) { (void)e; (void)c; }
JNIEXPORT jboolean JNICALL Java_com_codedisaster_steamworks_SteamAPI_isSteamRunningNative(JNIEnv *e, jclass c) { (void)e; (void)c; return JNI_FALSE; }
JNIEXPORT void JNICALL Java_com_codedisaster_steamworks_SteamAPI_releaseCurrentThreadMemory(JNIEnv *e, jclass c) { (void)e; (void)c; }
EOF
fi
gcc $ARCH_FLAGS -shared -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    "$BUILD_DIR/steamworks4j_stub.c" -o "$NAT_DIR/libsteamworks4j.so"
strip --strip-unneeded "$NAT_DIR/libsteamworks4j.so"
ln -sf libsteamworks4j.so "$NAT_DIR/libsteamworks4j64.so"

echo "[7/7] Building duosteam-jvm-bootstrap.jar..."
cat > "$BUILD_DIR/DuoSteamJvmBootstrap.java" <<'EOF'
import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Arrays;

public final class DuoSteamJvmBootstrap {
    private static void setStaticBool(String className, String fieldName, boolean value) {
        try {
            Class<?> cls = Class.forName(className);
            Field f = cls.getDeclaredField(fieldName);
            f.setAccessible(true);
            f.setBoolean(null, value);
        } catch (Throwable ignored) {}
    }

    private static void markGdxLoaded(String libName) {
        try {
            Class<?> cls = Class.forName("com.badlogic.gdx.utils.SharedLibraryLoader");
            Method m = cls.getMethod("setLoaded", String.class);
            m.invoke(null, libName);
        } catch (Throwable ignored) {}
    }

    private static void preloadNative(File natDir, String soFile, String gdxKey) {
        File f = new File(natDir, soFile);
        if (!f.isFile()) return;
        try {
            System.load(f.getAbsolutePath());
            if (gdxKey != null) markGdxLoaded(gdxKey);
        } catch (Throwable t) {
            System.err.println("[DuoSteamJVM] WARN preload " + soFile + ": " + t);
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 1) {
            System.err.println("Usage: DuoSteamJvmBootstrap <mainClass> [gameArgs...]");
            System.exit(2);
        }
        File natDir = new File(System.getProperty("duosteam.natives.dir", "/opt/duosteam/arm64-jvm/natives"));
        System.setProperty("org.lwjgl.librarypath", natDir.getAbsolutePath());
        System.setProperty("org.lwjgl.input.Mouse.allowNegativeMouseCoords", "true");
        if (System.getProperty("org.lwjgl.opengl.Window.undecorated") == null) {
            System.setProperty("org.lwjgl.opengl.Window.undecorated", "true");
        }

        setStaticBool("com.badlogic.gdx.utils.GdxNativesLoader", "disableNativesLoading", true);
        setStaticBool("com.badlogic.gdx.backends.lwjgl.LwjglNativesLoader", "load", false);

        preloadNative(natDir, "libgdx64.so", "gdx");
        preloadNative(natDir, "libgdx-freetype64.so", "gdx-freetype");
        preloadNative(natDir, "libgdx-controllers-desktop64.so", "gdx-controllers-desktop");
        preloadNative(natDir, "libsteamworks4j.so", null);

        try {
            Class<?> steamApi = Class.forName("com.codedisaster.steamworks.SteamAPI");
            steamApi.getMethod("skipLoadLibraries").invoke(null);
        } catch (Throwable ignored) {}

        Class<?> mainClass = Class.forName(args[0]);
        Method mainMethod = mainClass.getMethod("main", String[].class);
        mainMethod.invoke(null, (Object) Arrays.copyOfRange(args, 1, args.length));
    }
}
EOF
rm -rf "$BUILD_DIR/bootstrap-classes" && mkdir -p "$BUILD_DIR/bootstrap-classes"
javac --release 8 -Xlint:-options -d "$BUILD_DIR/bootstrap-classes" "$BUILD_DIR/DuoSteamJvmBootstrap.java"
jar cf "$OUT_DIR/duosteam-jvm-bootstrap.jar" -C "$BUILD_DIR/bootstrap-classes" .

rm -rf "$BUILD_DIR"
echo "Installed Native ARM64 JVM / libGDX Runtime to $OUT_DIR:"
ls -lh "$OUT_DIR/duosteam-jvm-bootstrap.jar" "$NAT_DIR/"
