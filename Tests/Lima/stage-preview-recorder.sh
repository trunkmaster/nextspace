#!/bin/sh
# Stage recording, frame extraction and playback with their Debian libraries.
set -eu
dest=${1:?pass a preview runtime directory}/recorder
mkdir -p "$dest/bin" "$dest/lib" "$dest/licenses"
for pkg in wf-recorder ffmpeg libavcodec61 libavformat61 libavdevice61 libavfilter10 libavutil59 \
    libswresample5 libswscale8 libpostproc58 libx264-164 libass9 libbs2b0 libdc1394-25 \
    libopenal1 libplacebo349 librubberband2 libsdl2-2.0-0 libunibreak6 libvidstab1.1 libxss1 libzimg2; do
  paths=$(dpkg-query -L "$pkg")
  printf '%s\n' "$paths" | while IFS= read -r lib; do
    case "$lib" in
      /usr/lib/*/*.so.*)
        # Store each library under its loader name, without distribution symlinks.
        if [ -f "$lib" ] && [ ! -L "$lib" ]; then
          name=$(LC_ALL=C readelf -d "$lib" | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p')
          [ -z "$name" ] || cp "$lib" "$dest/lib/$name"
        fi ;;
    esac
  done
  cp -L "/usr/share/doc/$pkg/copyright" "$dest/licenses/$pkg"
done
for tool in wf-recorder ffmpeg ffplay; do
  cp "/usr/bin/$tool" "$dest/lib/"
  cat > "$dest/bin/$tool" <<'WRAPPER'
#!/bin/sh
lib=${0%/*}/../lib
export LD_LIBRARY_PATH="$lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$lib/${0##*/}" "$@"
WRAPPER
  chmod 755 "$dest/bin/$tool"
done
