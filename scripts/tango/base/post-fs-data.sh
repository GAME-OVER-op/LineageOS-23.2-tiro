#!/system/bin/sh
MODDIR=${0%/*}
LOG=/data/adb/tango-boot.log

# WALT: отключить панику на 32-битных задачах (иначе sched-walt.ko BUG() -> ZTE dump mode)
echo 0 > /proc/sys/walt/panic_on_walt_bug 2>/dev/null || true

# ===== Tango boot watchdog =====
# При каждом старте создаём файл состояния в каталоге модуля. Фоновый цикл
# удаляет его после sys.boot_completed=1. Если предыдущая загрузка не дошла
# до boot_complete (файл ещё на месте) — отключаем модуль (touch disable)
# и перезагружаемся, чтобы телефон поднялся без нас.
WATCHDOG="$MODDIR/boot_watchdog.flag"
if [ -f "$WATCHDOG" ]; then
    echo "tango-watchdog: previous boot did not reach boot_completed; disabling module and rebooting" >> /dev/kmsg 2>/dev/null || true
    touch "$MODDIR/disable"
    sync
    /system/bin/reboot || true
    exit 0
fi
: > "$WATCHDOG"
# Ждём boot_completed до TANGO_BOOT_TIMEOUT секунд (обычно хватает 40).
# Не дождались — система висит на наших монтированиях: отключаем модуль
# (touch disable) и перезагружаемся, чтобы телефон поднялся чисто.
TANGO_BOOT_TIMEOUT=${TANGO_BOOT_TIMEOUT:-40}
nohup /system/bin/sh -c "
i=0
while [ \$i -lt $TANGO_BOOT_TIMEOUT ]; do
  [ \"\$(getprop sys.boot_completed)\" = \"1\" ] && rm -f '$WATCHDOG' && exit 0
  sleep 1
  i=\$((i+1))
done
echo \"tango-watchdog: no boot_completed within ${TANGO_BOOT_TIMEOUT}s; disabling module and rebooting\" >> /dev/kmsg 2>/dev/null || true
touch '$MODDIR/disable'
sync
/system/bin/reboot || true
" >/dev/null 2>&1 &
# ===== end watchdog =====

: > "$LOG" 2>/dev/null || true
nohup /system/bin/logcat -b all -v threadtime -f "$LOG" -r 2048 -n 4 \
    >/dev/null 2>&1 &

# ABI properties are intentionally NOT set here: init would start the missing
# 32-bit BoringSSL self-test at apexd.status=ready and reboot the device.
# They are applied manually with resetprop -n after boot instead.

for f in \
    "$MODDIR/system/bin/app_process32" \
    "$MODDIR/system/system_ext/bin/app_process32.real" \
    "$MODDIR/system/system_ext/bin/tango_bridge_launcher" \
    "$MODDIR/system/system_ext/bin/tango_translator"; do
    chcon u:object_r:zygote_exec:s0 "$f" 2>/dev/null || true
done
find "$MODDIR/system/system_ext/bin/t32" -type f -name '*.so' -exec \
    chcon u:object_r:system_lib_file:s0 {} + 2>/dev/null || true
chcon u:object_r:system_file:s0 \
    "$MODDIR/system/system_ext/bin/t32/runtime/apex/com.android.i18n/etc/icu/icudt76l.dat" 2>/dev/null || true
for f in "$MODDIR"/system/lib/*.so; do
    [ -f "$f" ] && chcon u:object_r:system_lib_file:s0 "$f" 2>/dev/null || true
done
for f in \
    "$MODDIR/system/system_ext/bin/t32/runtime/system/bin/bootstrap/linker" \
    "$MODDIR/system/system_ext/bin/t32/runtime/apex/com.android.runtime/bin/linker"; do
    chcon u:object_r:system_linker_exec:s0 "$f" 2>/dev/null || true
done
chmod 0755 "$MODDIR/system/bin/app_process32" "$MODDIR/system/bin/linker" \
    "$MODDIR/system/bin/crash_dump32" 2>/dev/null || true
chcon u:object_r:system_linker_exec:s0 "$MODDIR/system/bin/linker" 2>/dev/null || true
chcon u:object_r:crash_dump_exec:s0 "$MODDIR/system/bin/crash_dump32" 2>/dev/null || true
chmod 0666 /dev/tango32 2>/dev/null || true

# ART loads libicu_jni.so from the com_android_art namespace, which links into
# com_android_i18n. That namespace only searches /apex/com.android.i18n/lib,
# which this 64-bit-only ROM does not have. Add the donor 32-bit lib dirs to
# the linker config via a bind mount of a patched copy.
LC=/linkerconfig/ld.config.txt
LCT=/data/adb/tango-ld.config.txt
LC_LOG=/data/adb/tango-ldconfig.log
: > "$LC_LOG" 2>/dev/null || true
if [ -f "$LC" ]; then
    /system/bin/sed \
        -e '/^namespace\.com_android_i18n\.permitted\.paths = /a namespace.com_android_i18n.permitted.paths += /system_ext/bin/t32/runtime/apex/com.android.i18n/lib' \
        -e '/^namespace\.com_android_conscrypt\.permitted\.paths = /a namespace.com_android_conscrypt.permitted.paths += /system_ext/bin/t32/runtime/apex/com.android.conscrypt/lib' \
        -e 's|^namespace\.com_android_conscrypt\.link\.default\.shared_libs = |namespace.com_android_conscrypt.link.default.shared_libs = libcrypto.so:libjavacrypto.so:libssl.so:libc++.so:|g' \
        -e '/^namespace\.com_android_art\.permitted\.paths = /a namespace.com_android_art.permitted.paths += /system_ext/bin/t32/runtime/apex/com.android.art/lib' \
        -e 's|^namespace\.com_android_art\.link\.default\.shared_libs = |namespace.com_android_art.link.default.shared_libs = libart.so:libartbase.so:libopenjdkjvm.so:libopenjdk.so:libdexfile.so:libprofile.so:libnativeloader.so:libnativebridge.so:libsigchain.so:libnativehelper.so:libicu_jni.so:libicuuc.so:libicui18n.so:libicu.so:libandroidio.so:libexpat.so:libc++.so:libjavacore.so:|g' \
        -e 's|^namespace.default.link.com_android_i18n.shared_libs = |namespace.default.link.com_android_i18n.shared_libs = libicu_jni.so:|' \
        -e 's|^namespace\.\([a-z_0-9]*\)\.search\.paths = /apex/|namespace.\1.search.paths = /system/\${LIB}:/apex/|g' \
        "$LC" > "$LCT" 2>>"$LC_LOG"
    chcon u:object_r:linkerconfig_file:s0 "$LCT" 2>/dev/null || true
    /system/bin/mount -o bind "$LCT" "$LC" >>"$LC_LOG" 2>&1
    echo "bind rc=$?" >> "$LC_LOG" 2>/dev/null || true
else
    echo "missing $LC" >> "$LC_LOG" 2>/dev/null || true
fi
echo "tango-park: post-fs-data prepared" >> /dev/kmsg 2>/dev/null || true
