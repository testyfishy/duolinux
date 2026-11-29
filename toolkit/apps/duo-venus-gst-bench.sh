#!/usr/bin/env bash
set -euo pipefail

# DuoLinux Venus (Qualcomm AR50) GStreamer vs FFmpeg M2M verification suite.
# Keeps raw YUV peak size < 200 MB inside 512M /tmp tmpfs by cleaning per test.

WORK="/tmp/venus-gst-bench"
rm -rf "$WORK"
mkdir -p "$WORK"
DMESG_BEFORE="$(mktemp)"
DMESG_AFTER=""
cleanup() { rm -rf "$WORK" "$DMESG_BEFORE" "$DMESG_AFTER"; }
trap cleanup EXIT

dmesg > "$DMESG_BEFORE"

echo "=== DEVICE INFO ==="
uname -r
ls -l /dev/video0 /dev/video1
gst-launch-1.0 --version | head -n 2
ffmpeg -version | head -n 2

run_step() {
    local label="$1"
    shift
    local t0 t1 dt rc=0
    t0=$(date +%s%N)
    if timeout 30 "$@" >"$WORK/step.log" 2>&1; then
        rc=0
    else
        rc=$?
    fi
    t1=$(date +%s%N)
    dt=$(python3 -c "print(f'{($t1-$t0)/1e9:.3f}s')")
    echo "[$label] rc=$rc elapsed=$dt"
    if [ "$rc" -ne 0 ]; then
        tail -n 10 "$WORK/step.log" | sed 's/^/  ERR: /'
    fi
    return 0
}

calc_metrics() {
    local a="$1" b="$2" extra_b="${3:-}"
    # shellcheck disable=SC2086
    ffmpeg -nostdin -hide_banner -i "$a" $extra_b -i "$b" \
        -lavfi "[0:v]format=yuv420p,split[a1][a2];[1:v]format=yuv420p,split[b1][b2];[a1][b1]ssim;[a2][b2]psnr" \
        -f null - 2>&1 | grep -E 'SSIM|PSNR' | tr '\n' ' ' || true
}

echo ""
echo "=== 1. GENERATE COMPACT COMPRESSED TEST CLIPS (60f) ==="
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt yuv420p -c:v libx264 -profile:v high -bf 0 -b:v 4M "$WORK/ref720_bf0.mp4"
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt yuv420p -c:v libx264 -profile:v high -bf 2 -b:v 4M "$WORK/ref720_bf2.mp4"
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=30:duration=2 -pix_fmt yuv420p -c:v libx264 -profile:v high -bf 0 -b:v 8M "$WORK/ref1080_bf0.mp4"
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt yuv420p -c:v libx265 -preset fast -b:v 3M -tag:v hvc1 "$WORK/ref720_hevc.mp4"
ffmpeg -nostdin -y -hide_banner -loglevel error -i "$WORK/ref720_hevc.mp4" -an -c:v copy -bsf:v hevc_mp4toannexb "$WORK/ref720.h265"
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt yuv420p -c:v libvpx -b:v 3M "$WORK/ref720_vp8.webm"
ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt yuv420p -c:v libvpx-vp9 -b:v 3M "$WORK/ref720_vp9.webm"

echo ""
echo "=== 2. GSTREAMER V4L2 DECODE TIMINGS & FIDELITY (one raw YUV at a time) ==="
run_step "gst_dec_h264_720p_bf0" gst-launch-1.0 -q filesrc location="$WORK/ref720_bf0.mp4" ! qtdemux ! h264parse ! v4l2h264dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_h264_720p_bf2" gst-launch-1.0 -q filesrc location="$WORK/ref720_bf2.mp4" ! qtdemux ! h264parse ! v4l2h264dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_h264_1080p_bf0" gst-launch-1.0 -q filesrc location="$WORK/ref1080_bf0.mp4" ! qtdemux ! h264parse ! v4l2h264dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_h265_720p_mp4" gst-launch-1.0 -q filesrc location="$WORK/ref720_hevc.mp4" ! qtdemux ! h265parse ! v4l2h265dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_h265_720p_raw" gst-launch-1.0 -q filesrc location="$WORK/ref720.h265" ! h265parse ! v4l2h265dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_vp8_720p" gst-launch-1.0 -q filesrc location="$WORK/ref720_vp8.webm" ! matroskademux ! v4l2vp8dec ! video/x-raw,format=NV12 ! fakesink sync=false
run_step "gst_dec_vp9_720p" gst-launch-1.0 -q filesrc location="$WORK/ref720_vp9.webm" ! matroskademux ! vp9parse ! v4l2vp9dec ! video/x-raw,format=NV12 ! fakesink sync=false

check_dec_fidelity() {
    local label="$1" src="$2" dim="$3" pipe="$4"
    gst-launch-1.0 -q $pipe ! videoconvert ! video/x-raw,format=I420 ! filesink location="$WORK/dec.yuv"
    ffmpeg -nostdin -y -hide_banner -loglevel error -i "$WORK/$src" -pix_fmt yuv420p "$WORK/sw.yuv"
    local m sz_hw sz_sw
    sz_hw=$(stat -c%s "$WORK/dec.yuv")
    sz_sw=$(stat -c%s "$WORK/sw.yuv")
    m=$(ffmpeg -nostdin -hide_banner -f rawvideo -pix_fmt yuv420p -s "$dim" -r 30 -i "$WORK/dec.yuv" -f rawvideo -pix_fmt yuv420p -s "$dim" -r 30 -i "$WORK/sw.yuv" -lavfi "[0:v]split[a1][a2];[1:v]split[b1][b2];[a1][b1]ssim;[a2][b2]psnr" -f null - 2>&1 | grep -E 'SSIM|PSNR' | tr '\n' ' ' || true)
    echo "  [$label] hw_bytes=$sz_hw sw_bytes=$sz_sw $m"
    rm -f "$WORK/dec.yuv" "$WORK/sw.yuv"
}

check_dec_fidelity "dec_h264_720p_bf0" "ref720_bf0.mp4" "1280x720" "filesrc location=$WORK/ref720_bf0.mp4 ! qtdemux ! h264parse ! v4l2h264dec"
check_dec_fidelity "dec_h264_720p_bf2" "ref720_bf2.mp4" "1280x720" "filesrc location=$WORK/ref720_bf2.mp4 ! qtdemux ! h264parse ! v4l2h264dec"
check_dec_fidelity "dec_h264_1080p_bf0" "ref1080_bf0.mp4" "1920x1080" "filesrc location=$WORK/ref1080_bf0.mp4 ! qtdemux ! h264parse ! v4l2h264dec"
check_dec_fidelity "dec_h265_720p_raw" "ref720_hevc.mp4" "1280x720" "filesrc location=$WORK/ref720.h265 ! h265parse ! v4l2h265dec"
check_dec_fidelity "dec_vp8_720p" "ref720_vp8.webm" "1280x720" "filesrc location=$WORK/ref720_vp8.webm ! matroskademux ! v4l2vp8dec"
check_dec_fidelity "dec_vp9_720p" "ref720_vp9.webm" "1280x720" "filesrc location=$WORK/ref720_vp9.webm ! matroskademux ! vp9parse ! v4l2vp9dec"

echo ""
echo "=== 3. GSTREAMER V4L2 ENCODE TIMINGS & FIDELITY ==="
check_enc() {
    local label="$1" dim="$2" w="$3" h="$4" enc_pipe="$5" out="$6"
    ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i "testsrc2=size=${dim}:rate=30:duration=2" -pix_fmt nv12 "$WORK/ref.yuv"
    run_step "$label" bash -lc "gst-launch-1.0 -q filesrc location='$WORK/ref.yuv' ! rawvideoparse format=nv12 width=$w height=$h framerate=30/1 ! video/x-raw,colorimetry=bt601 ! videoconvert ! $enc_pipe ! filesink location='$WORK/$out'"
    if [ -s "$WORK/$out" ]; then
        local info sz m
        info=$(ffprobe -v error -select_streams v:0 -count_frames -show_entries stream=codec_name,width,height,color_range,color_space,nb_read_frames -of csv=p=0 "$WORK/$out" 2>/dev/null || echo "probe_failed")
        sz=$(stat -c%s "$WORK/$out")
        m=$(calc_metrics "$WORK/$out" "$WORK/ref.yuv" "-f rawvideo -pix_fmt nv12 -s $dim -r 30")
        echo "  [$label] bytes=$sz stream=$info $m"
    fi
    rm -f "$WORK/ref.yuv"
}

check_enc "gst_enc_h264_480p" "640x480" 640 480 'v4l2h264enc extra-controls="controls,video_bitrate=2000000" ! h264parse ! mp4mux' "enc480.mp4"
check_enc "gst_enc_h264_720p" "1280x720" 1280 720 'v4l2h264enc extra-controls="controls,video_bitrate=4000000" ! h264parse ! mp4mux' "enc720.mp4"
check_enc "gst_enc_h264_1080p" "1920x1080" 1920 1080 'v4l2h264enc extra-controls="controls,video_bitrate=8000000" ! h264parse ! mp4mux' "enc1080.mp4"
check_enc "gst_enc_h265_720p" "1280x720" 1280 720 'v4l2h265enc extra-controls="controls,video_bitrate=3000000" ! h265parse ! mp4mux' "enc720_hevc.mp4"
check_enc "gst_enc_vp8_720p" "1280x720" 1280 720 'v4l2vp8enc ! webmmux' "enc720_vp8.webm"

echo ""
echo "=== 4. FFMPEG QUIRK CROSS-CHECK ==="
run_step "ffmpeg_dec_1080p_default" ffmpeg -nostdin -y -hide_banner -loglevel error -c:v h264_v4l2m2m -i "$WORK/ref1080_bf0.mp4" -f null -
run_step "ffmpeg_dec_720p_bf2_default" ffmpeg -nostdin -y -hide_banner -loglevel error -c:v h264_v4l2m2m -i "$WORK/ref720_bf2.mp4" -f null -
run_step "ffmpeg_dec_hevc_mp4" ffmpeg -nostdin -y -hide_banner -loglevel error -c:v hevc_v4l2m2m -i "$WORK/ref720_hevc.mp4" -f null -
run_step "ffmpeg_dec_hevc_raw" ffmpeg -nostdin -y -hide_banner -loglevel error -c:v hevc_v4l2m2m -i "$WORK/ref720.h265" -f null -
run_step "ffmpeg_enc_480p_nv12" ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=640x480:rate=30:duration=2 -pix_fmt nv12 -c:v h264_v4l2m2m -b:v 2M "$WORK/ff_enc480.mp4"
run_step "ffmpeg_enc_720p_nv12" ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=2 -pix_fmt nv12 -c:v h264_v4l2m2m -b:v 4M "$WORK/ff_enc720.mp4"
run_step "ffmpeg_enc_1080p_nv12" ffmpeg -nostdin -y -hide_banner -loglevel error -f lavfi -i testsrc2=size=1920x1080:rate=30:duration=2 -pix_fmt nv12 -c:v h264_v4l2m2m -b:v 8M "$WORK/ff_enc1080.mp4"

echo ""
echo "=== 5. NEW DMESG LINES ==="
DMESG_AFTER="$(mktemp)"
dmesg > "$DMESG_AFTER"
diff -u "$DMESG_BEFORE" "$DMESG_AFTER" | grep '^+' | grep -v '^+++' | tail -n 40 || echo "No new dmesg lines"
