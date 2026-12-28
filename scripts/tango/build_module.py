#!/usr/bin/env python3
"""Сборка чистого донор-модуля Tango: framework-часть из нашей сборки (32-бит,
без вендорного кода OPlus), вендорская GPU-часть и транслятор — из донора OPlus.
Все важные артефакты — на постоянных дисках (пользовательское правило: не в /tmp)."""
import os, shutil, subprocess, sys

SRC = "/mnt/axion-src/lineage-tiro-23.2/source/out/target/product/tiro"
WORK = "/mnt/axion-build/lineage-tiro-23.2/tango-work/work"
BASE = "/mnt/axion-build/lineage-tiro-23.2/tango-work/base"
OUT = "/mnt/axion-build/lineage-tiro-23.2/tiro-tango-clean-donor-20261228.zip"
RT = os.path.join(WORK, "system/system_ext/bin/t32/runtime")

def sh(cmd):
    r = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAIL:", cmd, "\n", r.stdout, r.stderr); sys.exit(1)

def copytree(src, dst):
    if os.path.isdir(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst, symlinks=True)

def copyfile(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)

# 0) чистая рабочая копия базы
if os.path.exists(WORK):
    shutil.rmtree(WORK)
shutil.copytree(BASE, WORK, symlinks=True)

# 1) system/lib: наша 32-битная система библиотек (заменяет донорскую целиком)
copytree(os.path.join(SRC, "system/lib"), os.path.join(WORK, "system/lib"))
copytree(os.path.join(SRC, "system/lib"), os.path.join(RT, "system/lib"))
print("system/lib файлов:", len(os.listdir(os.path.join(WORK, "system/lib"))))

# 1b) донорские танго-специфичные библиотеки, которых нет в нашей сборке —
#     добавить поверх (libtango_fd_compat.so нужен донорскому лаунчеру/транслятору)
donor_lib = os.path.join(BASE, "system/lib")
for tree in (os.path.join(WORK, "system/lib"), os.path.join(RT, "system/lib")):
    for f in os.listdir(donor_lib):
        dst = os.path.join(tree, f)
        src = os.path.join(donor_lib, f)
        if os.path.exists(dst) or os.path.islink(dst):
            continue
        if os.path.islink(src):
            target = os.readlink(src)
            if os.path.isabs(target) or os.path.exists(os.path.join(donor_lib, target)):
                os.symlink(target, dst)
            else:
                print("пропуск битого симлинка:", f, "->", target)
        elif os.path.isfile(src):
            try:
                shutil.copy2(src, dst)
                print("донор-экстра:", f)
            except OSError as e:
                print("пропуск:", f, e)

# 1b+) донорская libjavacrypto.so не годится: она под их conscrypt-java, а наши
#      классы (boot-classpath) объявляют методы, которых в ней нет (X509_REVOKED_free
#      и др.) → RegisterNatives NoSuchMethodError → JNI FatalError → abort прелоада.
#      Заменяем на НАШ 32-бит apex-payload conscrypt (совпадает с нашими jar).
for tree in (os.path.join(WORK, "system/lib"), os.path.join(RT, "system/lib")):
    src_ours = os.path.join(SRC, "apex/com.android.conscrypt/lib/libjavacrypto.so")
    dst = os.path.join(tree, "libjavacrypto.so")
    if os.path.isfile(src_ours):
        shutil.copy2(src_ours, dst)
        print("conscrypt-native из apex-payload:", dst)

# 1c) app_process32.real в РАНТАЙМ-дереве — тоже наш (лаунчер запускает его!)
copyfile(os.path.join(SRC, "system/bin/app_process32"),
         os.path.join(RT, "system_ext/bin/app_process32.real"))

# 1d) бионик-симлинки (libc/libm/libdl/libdl_android → /apex/...) заменить
#     реальными файлами: линкер гостя не резолвит апексные пути на этом этапе
for tree in (os.path.join(WORK, "system/lib"), os.path.join(RT, "system/lib")):
    for f in os.listdir(tree):
        p = os.path.join(tree, f)
        if not os.path.islink(p):
            continue
        target = os.readlink(p)
        if target.startswith("/apex/"):
            src_real = os.path.join(SRC, "apex", target[len("/apex/"):])
            if os.path.isfile(src_real):
                os.remove(p)
                shutil.copy2(src_real, p)
                print("симлинк→файл:", f)

# 1e) ART-стек: наш 32-бит (апекс com.android.art) ПОВЕРХ донорского.
#     Гость резолвит libart из /system/lib (дефолт namespace): донорский
#     libart (Android 15, с jniMethodFormat) несовместим с нашим framework.jar
#     — источник SIGSEGV в preload и нерабочего dex2oat32.
art_lib = os.path.join(SRC, "apex/com.android.art/lib")
for tree in (os.path.join(WORK, "system/lib"), os.path.join(RT, "system/lib")):
    for f in os.listdir(art_lib):
        shutil.copy2(os.path.join(art_lib, f), os.path.join(tree, f))
print("ART-библиотеки наши:", len(os.listdir(art_lib)))

# 2) framework.jar — наш текущий
copyfile(os.path.join(SRC, "system/framework/framework.jar"),
         os.path.join(WORK, "system/framework/framework.jar"))

# 2b) arm32 boot image: CC-собранный verify-вариант (KV concurrent-copying=true,
#     согласован с гостевым CC-рантаймом под транслятором). Путь резолюции
#     гостя: /system/framework/boot.art → GetSystemImageFilename вставляет
#     <isa>/ → /system/framework/arm/boot.art (+boot.oat); vdex берётся из
#     корня /system/framework/boot*.vdex (прошивочный, нейтральный).
bootimg_src = "/mnt/axion-build/lineage-tiro-23.2/tango-work/armimg/verify"
if not os.path.isfile(os.path.join(bootimg_src, "boot.art")):
    bootimg_src = "/tmp/opencode/armimg/verify"
bootimg_dst = os.path.join(WORK, "system/framework/arm")
if os.path.isdir(bootimg_src) and any(f.endswith((".art", ".oat", ".vdex")) for f in os.listdir(bootimg_src)):
    n = 0
    os.makedirs(bootimg_dst, exist_ok=True)
    for f in os.listdir(bootimg_src):
        if f.endswith((".art", ".oat", ".vdex")):
            copyfile(os.path.join(bootimg_src, f), os.path.join(bootimg_dst, f))
            n += 1
    print("boot image arm32:", n, "файлов из", bootimg_src)
else:
    print("НЕТ arm32 boot image:", bootimg_src)

# 3) app_process32.real — наш (32-бит, из нашего дерева)
copyfile(os.path.join(SRC, "system/bin/app_process32"),
         os.path.join(WORK, "system/system_ext/bin/app_process32.real"))

# 4) linker в module system/bin — наш 32-бит линкер из apex runtime
copyfile(os.path.join(SRC, "apex/com.android.runtime/bin/linker"),
         os.path.join(WORK, "system/bin/linker"))
# 4b) crash_dump32 — наш (донорский не совпадает по версии рантайма,
#     без него tombstone гостя не создаётся)
copyfile(os.path.join(SRC, "apex/com.android.runtime/bin/crash_dump32"),
         os.path.join(WORK, "system/bin/crash_dump32"))
copyfile(os.path.join(SRC, "apex/com.android.runtime/bin/crash_dump32"),
         os.path.join(RT, "system/bin/crash_dump32"))

# 5) bootstrap linker в runtime tree
copyfile(os.path.join(SRC, "apex/com.android.runtime/bin/linker"),
         os.path.join(RT, "system/bin/bootstrap/linker"))

# 6) апексы runtime-дерева: payload lib/ = наша 32-бит плоская структура
APEXES = ["com.android.art", "com.android.runtime", "com.android.conscrypt",
          "com.android.media", "com.android.adbd", "com.android.mediaprovider",
          "com.android.neuralnetworks", "com.android.os.statsd",
          "com.android.tethering", "com.android.i18n"]
for name in APEXES:
    src_apex = os.path.join(SRC, "apex", name)
    dst_apex = os.path.join(RT, "apex", name)
    if not os.path.isdir(src_apex):
        print("нет в нашей сборке:", name); continue
    # lib/ — целиком наша (в staging lib/ = 32-бит плоско)
    if os.path.isdir(os.path.join(src_apex, "lib")):
        copytree(os.path.join(src_apex, "lib"), os.path.join(dst_apex, "lib"))
    # bin/: только *32-именованные бинарники
    src_bin = os.path.join(src_apex, "bin")
    if os.path.isdir(src_bin):
        os.makedirs(os.path.join(dst_apex, "bin"), exist_ok=True)
        for f in os.listdir(src_bin):
            if f.endswith("32"):
                copyfile(os.path.join(src_bin, f), os.path.join(dst_apex, "bin", f))
    # etc/icu для i18n
    if name == "com.android.i18n":
        icu = os.path.join(src_apex, "etc/icu")
        if os.path.isdir(icu):
            copytree(icu, os.path.join(dst_apex, "etc/icu"))
    # javalib — наши jar (версия совпадает с framework.jar)
    src_jar = os.path.join(src_apex, "javalib")
    if os.path.isdir(src_jar):
        jdst = os.path.join(WORK, "system/system_ext/tango32/apex-javalib", name)
        os.makedirs(jdst, exist_ok=True)
        for f in os.listdir(src_jar):
            if f.endswith(".jar"):
                copyfile(os.path.join(src_jar, f), os.path.join(jdst, f))
    print("apex готов:", name)

# 7) module.prop: версия
mp = os.path.join(WORK, "module.prop")
with open(mp) as f: lines = f.readlines()
out = []
for l in lines:
    if l.startswith("name="): out.append("name=Tango clean donor for tiro (AOSP 32-bit runtime)\n")
    elif l.startswith("version="): out.append("version=20261228-clean-donor\n")
    elif l.startswith("versionCode="): out.append("versionCode=103\n")
    else: out.append(l)
with open(mp, "w") as f: f.writelines(out)

# 8) упаковать
if os.path.exists(OUT): os.remove(OUT)
os.makedirs(os.path.dirname(OUT), exist_ok=True)
r = subprocess.run(f'cd "{WORK}" && zip -qr "{OUT}" .', shell=True, capture_output=True, text=True)
if r.returncode != 0:
    print("zip FAIL", r.stderr); sys.exit(1)
subprocess.run(f'sha256sum "{OUT}" > "{OUT}.sha256"', shell=True)
r = subprocess.run(f'unzip -tq "{OUT}" | tail -1', shell=True, capture_output=True, text=True)
print(r.stdout.strip())
print("размер:", os.path.getsize(OUT))
