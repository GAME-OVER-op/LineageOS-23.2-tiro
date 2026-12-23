# Tango 32-bit (arm translation) for tiro — рабочий каталог

Цель: полноценная поддержка 32-бит приложений на SM8650 через бинарную
трансляцию Tango (драйвер tango32 в ядре kurumi). Гостевой 32-битный
zygote собирается из ЧИСТОГО дерева LineageOS (без вендорного кода OPlus),
донор от OPlus используется только для GPU-блобов (adreno egl/vulkan),
транслятора и лаунчера.

## Ключевые факты (см. также MEMORY.md на машине сборки)

1. ARMv9.2 ядра SM8650 не имеют AArch32 — нативный zygote32 невозможен.
2. Сборка 32-бит рантайма: TARGET_2ND_ARCH (arm, armv8-2a) в
   device/nubia/sm8650-common/BoardConfigCommon.mk + ZYGOTE_FORCE_64=true
   в device/nubia/tiro/lineage_tiro.mk (загрузка остаётся 64-бит).
3. Патчи в исходниках (в snapshot/):
   - system/core/debuggerd/handler/debuggerd_handler.cpp — путь crash_dump32
     в t32-рантайм-дерево (гость пишет tombstone ABI arm);
   - art/runtime/class_linker.cc, native/java_lang_Class.cc,
     openjdkjvm/OpenjdkJvm.cc, runtime/jni/java_vm_ext.cc, runtime/fault_handler.cc,
     libcore/ojluni/src/main/native/Runtime.c — отладочные [cls]/[er]/[fn]/[jn]/[dl]/[nl]
     метки (fprintf в stderr, только __arm__); удалить после диагностики;
   - fault_handler.cc: неклеймленный SIGSEGV в госте печатает контекст
     (регистры/PC) и ЗАМОРАЖИВАЕТ поток — состояние остаётся в RAM для
     снятия дампа через EDL (`edl --vid 19d2 --pid 0112 memorydump`).
4. Boot image для гостя ОБЯЗАТЕЛЬНО под CC (read barriers): dexpreopt собирает
   образ с -Xgc:CMC (KV concurrent-copying=false), а гостевой runtime = CC,
   проверка oat↔runtime валится. Регенерация: scripts/tango/regen-boot-image.sh
   (убирает -Xgc:CMC из invocation; debug-компилятор dex2oatd падает на DCHECK
   class-inl.h:612, нужен release dex2oat).
5. CMC в госте НЕВОЗМОЖЕН: tango32 не прокидывает UFFD ioctls (ENOTTY) —
   гость всегда CC.
6. Прошивочные jar'ы в /apex/com.android.art/javalib побайтово равны нашим
   staging jar'ам — бинды javalib не нужны.
7. DONOR odrefresh-кэш /data/misc/apexdata/com.android.art/dalvik-cache/arm
   перехватывает резолюцию образа — переименовать (arm-donor-bak).
8. dalvik.vm.boot-image=/system/framework/boot.art — безопасно (для 64-бит это
   то же самое, что дефолт); ro.product.cpu.abilist32 нужен только на время
   теста гостя (в живой системе держать нельзя — каскады).

## Тест гостя (ручной)

```
adb root
# в одной shell-команде:
# resetprop dalvik.vm.boot-image /system/framework/boot.art
# resetprop dalvik.vm.usejit false
# resetprop ro.product.cpu.abilist32 'armeabi-v7a armeabi' (+4 пропа)
# timeout 120 /system_ext/bin/app_process32.real -Xzygote /system/bin \
#   --zygote --socket-name=tango_test --abi-list=armeabi-v7a,armeabi
# после теста вернуть abilist/abilist32 к прошивочным значениям
```

/app_process32 в модуле — это sh-обёртка донора, запускающая
tango_bridge_launcher (биндит ДОНОРСКИЕ jar'ы!) — для чистых тестов
использовать app_process32.real напрямую.

## Сборка модуля

scripts/tango/build_module.py (пути под машину сборки; base = распакованный
tiro-tango-userspace-20261216cm-sysprop-hybrid.zip).
