#!/bin/bash
# Регенерация arm32 boot image ПОД CC (KV concurrent-copying=true) для гостя tango.
# Требует: собранное дерево LineageOS (out/) и release-компилятор dex2oat.
# Результат: каталог с boot.art/boot.oat + per-jar (.art/.oat/.vdex),
# который build_module.py кладёт в system/framework/arm/.
# Путь резолюции гостя: /system/framework/boot.art -> <isa>/boot.art;
# vdex берётся из корня /system/framework/boot*.vdex (прошивочный, нейтральный).
set -e
SRC=/mnt/axion-src/lineage-tiro-23.2/source
NEW=${1:-$SRC/../tango-work/armimg/verify}
rm -rf "$NEW" && mkdir -p "$NEW/unstripped"
R="$SRC/out/soong/dexpreopt_arm64/dex_bootjars/android/system/framework"
python3 - "$R" "$NEW" <<'PYEOF'
import sys
r, new = sys.argv[1], sys.argv[2]
inv = open(r + "/arm/boot.invocation").read()
inv = inv.replace("--runtime-arg\n-Xgc:CMC\n", "")          # важнейшее: CC вместо CMC
inv = inv.replace("--compiler-filter=speed-profile", "--compiler-filter=verify")
inv = inv.replace("--oat-symbols=out/soong/dexpreopt_arm64/dex_bootjars_unstripped/android/system/framework/arm/boot.oat",
                  f"--oat-symbols={new}/unstripped/boot.oat")
inv = inv.replace("--oat-file=out/soong/dexpreopt_arm64/dex_bootjars/android/system/framework/arm/boot.oat",
                  f"--oat-file={new}/boot.oat")
inv = inv.replace("--image=out/soong/dexpreopt_arm64/dex_bootjars/android/system/framework/arm/boot.art",
                  f"--image={new}/boot.art")
inv = inv.replace("--write-invocation-to=out/soong/dexpreopt_arm64/dex_bootjars/android/system/framework/arm/boot.invocation",
                  f"--write-invocation-to={new}/built.invocation")
open(f"{new}/inv.txt", "w").write(inv)
PYEOF
cd "$SRC"
out/host/linux-x86/bin/dex2oat $(tail -n +2 "$NEW/inv.txt") > "$NEW/dex2oat.log 2>&1"
echo "rc=$?"
python3 - "$NEW" <<'PYEOF'
import sys
d = open(sys.argv[1] + "/boot.oat", "rb").read(4096)
i = d.find(b"concurrent-copying")
j = d.find(b"\x00", i)
print("KV concurrent-copying:", d[j+1:d.find(b"\x00", j+1)].decode())
PYEOF
