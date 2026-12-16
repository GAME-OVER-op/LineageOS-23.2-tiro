# Tango 32-bit userspace — status: NOT WORKING

This branch preserves the experimental 32-bit Tango userspace work. It is kept
separately from `frame-generation` because the experiment is unfinished.

## What was done

- `frameworks/base/core/java/android/os/SystemProperties.java` keeps the native
  declarations required by `libandroid_runtime.so::register_android_os_SystemProperties`,
  but routes calls through Java fallbacks in a translated 32-bit process
  (`TANGO_32BIT` / `tangoGet*`). In 64-bit processes the original native methods
  are still used, so a normal boot succeeds.
- A KernelSU module supplies `/system_ext/bin/t32` donor ARM32 runtime, zygote
  parking, binfmt/sepolicy, ABI properties via `resetprop -n`, and the patched
  dexed `framework.jar`. Built module:
  `/mnt/axion-build/lineage-tiro-23.2/tiro-tango-userspace-20261216cm-sysprop-hybrid.zip`

## Result

- Device boots with the module enabled; `zygote64` and `system_server` run.
- Manual 32-bit zygote test fails:
  - `TANGO_MANUAL=1 /system/bin/app_process32 -Xzygote /system/bin --zygote --start-system-server`
  - ABI is now detected (`--cpu-abilist=armeabi-v7a armeabi`).
  - Crash: `register_android_os_SystemProperties+142`,
    `Invalid jniMethodFormat: could not find '${method}' in pattern`,
    `translator exit=134`.

## Why it fails

`strace` shows `tango_translator` looking for patched `.tango` copies of system
libraries, including `/system/lib/libandroid_runtime.so.tango`, but none are
present. The unpatched OPlus donor `libandroid_runtime.so` has
`android::jniMethodFormat` initialized without the `${method}` placeholder,
so `RegisterNatives` aborts when registering `SystemProperties` methods.

## Missing pieces

- Patched `libandroid_runtime.so.tango` (and other `.tango` library copies) or
  the generator that produced them (`build-tango-park.py`, `jni_map.json`).
- These were not found in the source tree, backups, or published repositories.

Until these are restored, 32-bit emulation remains non-functional.
