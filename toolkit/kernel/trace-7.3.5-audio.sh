#!/usr/bin/env bash
set -euo pipefail

# Non-destructive APR + ALSA + ftrace diagnostic capture script for debugging
# MultiMedia1 PCM stalls on Linux 7.3.5-nf (run on Duo Lite as root).

OUT_DIR="${1:-/tmp/duo-audio-trace-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$OUT_DIR"

echo "Saving trace bundle to $OUT_DIR"
uname -a > "$OUT_DIR/uname.txt"
dmesg > "$OUT_DIR/dmesg.before.txt"

cleanup() {
    if [ -w /sys/kernel/debug/tracing/tracing_on ]; then
        echo 0 > /sys/kernel/debug/tracing/tracing_on || true
        echo nop > /sys/kernel/debug/tracing/current_tracer || true
        : > /sys/kernel/debug/tracing/set_ftrace_filter || true
    fi
    if [ -w /sys/kernel/debug/dynamic_debug/control ]; then
        echo "file q6asm*.c -p" > /sys/kernel/debug/dynamic_debug/control || true
        echo "file q6afe*.c -p" > /sys/kernel/debug/dynamic_debug/control || true
        echo "file apr.c -p" > /sys/kernel/debug/dynamic_debug/control || true
    fi
}
trap cleanup EXIT

if [ -w /sys/kernel/debug/dynamic_debug/control ]; then
    echo "file q6asm*.c +p" > /sys/kernel/debug/dynamic_debug/control || true
    echo "file q6afe*.c +p" > /sys/kernel/debug/dynamic_debug/control || true
    echo "file apr.c +p" > /sys/kernel/debug/dynamic_debug/control || true
fi

if [ -d /sys/kernel/debug/tracing ]; then
    T=/sys/kernel/debug/tracing
    echo 0 > "$T/tracing_on"
    : > "$T/trace"
    echo function > "$T/current_tracer"
    {
        grep -E '^(q6asm_|q6afe_|sm8250_|aw88166_|rx_macro_|tx_macro_|va_macro_)' "$T/available_filter_functions" || true
    } > "$T/set_ftrace_filter"
    echo 1 > "$T/tracing_on"
fi

# Generate 2s 440 Hz stereo S16_LE WAV test signal (works cleanly with Python alone)
python3 - "$OUT_DIR/sine.wav" <<'PY'
import math, struct, sys, wave
rate = 48000
frames = []
for i in range(rate * 2):
    v = int(8000 * math.sin(2.0 * math.pi * 440.0 * i / rate))
    frames.append(struct.pack("<hh", v, v))
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(b"".join(frames))
PY

(
    for i in 1 2 3 4 5 6; do
        echo "--- sample $i ---"
        cat /proc/asound/card0/pcm0p/sub0/status 2>&1 || true
        cat /proc/asound/card0/pcm0p/sub0/hw_params 2>&1 || true
        grep -E 'lpass|mi2s|macro|aw88' /sys/kernel/debug/clk/clk_summary 2>/dev/null || true
        sleep 1
    done
) > "$OUT_DIR/proc_and_clk_samples.txt" &
MON_PID=$!

set +e
timeout 8 aplay -D hw:0,0 "$OUT_DIR/sine.wav" > "$OUT_DIR/aplay.log" 2>&1
APLAY_RC=$?
set -e
echo "aplay exit code: $APLAY_RC" | tee "$OUT_DIR/result.txt"
wait "$MON_PID" || true

[ -r /sys/kernel/debug/tracing/trace ] && cp /sys/kernel/debug/tracing/trace "$OUT_DIR/ftrace.txt"
for d in /sys/bus/platform/devices/*macro*/power/runtime_status; do
    [ -r "$d" ] && echo "$d: $(cat "$d")" >> "$OUT_DIR/pm_runtime.txt"
done
dmesg > "$OUT_DIR/dmesg.after.txt"
diff -u "$OUT_DIR/dmesg.before.txt" "$OUT_DIR/dmesg.after.txt" > "$OUT_DIR/dmesg.delta.diff" || true
echo "Trace complete under $OUT_DIR"
