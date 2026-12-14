#!/system/bin/sh
MODDIR=${0%/*}
PATCHER="$MODDIR/bin/arm64/netd_patcher"

echo ""
echo "=============================================="
echo "  PROJECT XPIDER"
echo "  Universal Hotspot & Tethering Fix (A15-A17)"
echo "=============================================="
echo "- Kernel  : $(uname -r)"
echo "- dnsmasq : $(pidof dnsmasq || echo 'Not running')"
echo "- Port 53 : $(ss -tuln 2>/dev/null | grep -c ':53 ' || echo 0) socket(s)"
echo ""
echo "- netd Status:"
CHK=$("$PATCHER" --check /system/bin/netd 2>&1)
echo "$CHK" | sed 's/^/  /'

if echo "$CHK" | grep -q '^STATUS=STOCK'; then
  echo ""
  echo "- Stock netd detected! Patching now..."
  mkdir -p "$MODDIR/system/bin" "$MODDIR/backup"
  [ ! -f "$MODDIR/backup/netd.orig" ] && cp -f /system/bin/netd "$MODDIR/backup/netd.orig"
  if "$PATCHER" --patch /system/bin/netd "$MODDIR/system/bin/netd"; then
    chown 0:2000 "$MODDIR/system/bin/netd"
    chmod 0755 "$MODDIR/system/bin/netd"
    chcon u:object_r:netd_exec:s0 "$MODDIR/system/bin/netd" 2>/dev/null
    echo "- Patched! Reboot your device to apply."
  else
    rm -f "$MODDIR/system/bin/netd"
    echo "[!] Patch failed."
  fi
fi

# Launch WebUI if KsuWebUIStandalone is installed
if pm path io.github.a13e300.ksuwebui >/dev/null 2>&1; then
  echo ""
  echo "- Opening Project Xpider WebUI..."
  am start -n io.github.a13e300.ksuwebui/.WebUIActivity -e id universal_hotspot_netd_fix >/dev/null 2>&1
else
  echo ""
  echo "- Tip: Install KsuWebUI or MMRL to open the graphical WebUI."
fi
echo ""
