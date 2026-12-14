#!/system/bin/sh
ui_print ""
ui_print "=============================================="
ui_print "  PROJECT XPIDER"
ui_print "  Universal Hotspot & Tethering Fix (A15-A17) "
ui_print "  Dynamic netd Patcher + WebUI | by Nholm     "
ui_print "=============================================="
ui_print ""

if [ "$ARCH" != "arm64" ]; then
  abort "[!] Only arm64 (AArch64) devices are supported."
fi

PATCHER="$MODPATH/bin/arm64/netd_patcher"
chmod 0755 "$PATCHER"

KVER=$(uname -r)
ui_print "- Kernel: $KVER"

# Locate clean source netd (avoid re-reading already-mounted module file if possible)
SRC_NETD="/system/bin/netd"
mkdir -p "$MODPATH/backup" "$MODPATH/system/bin"

ui_print "- Inspecting $SRC_NETD..."
CHECK_OUT=$("$PATCHER" --check "$SRC_NETD" 2>&1)
CHECK_RC=$?
echo "$CHECK_OUT" | while IFS= read -r line; do
  ui_print "  $line"
done

if [ "$CHECK_RC" -eq 0 ]; then
  STATUS_LINE=$(echo "$CHECK_OUT" | grep '^STATUS=' | head -n1 | cut -d= -f2)
  if [ "$STATUS_LINE" = "STOCK" ]; then
    cp -f "$SRC_NETD" "$MODPATH/backup/netd.orig"
    chmod 0644 "$MODPATH/backup/netd.orig"
    ui_print "- Saved stock netd backup."
  fi

  ui_print "- Patching netd dynamically..."
  PATCH_OUT=$("$PATCHER" --patch "$SRC_NETD" "$MODPATH/system/bin/netd" 2>&1)
  PATCH_RC=$?
  echo "$PATCH_OUT" | while IFS= read -r line; do
    ui_print "  $line"
  done
  if [ "$PATCH_RC" -ne 0 ]; then
    rm -rf "$MODPATH/system"
    abort "[!] Patching failed! Aborting."
  fi
  set_perm "$MODPATH/system/bin/netd" 0 2000 0755 u:object_r:netd_exec:s0
  ui_print "- Patched netd installed! Reboot to activate."
else
  rm -rf "$MODPATH/system"
  ui_print "[!] netd layout not recognized ($CHECK_RC)."
  ui_print "    Module installed in WebUI-only mode (no changes applied)."
fi

set_perm "$PATCHER" 0 0 0755
set_perm "$MODPATH/action.sh" 0 0 0755
ui_print "- WebUI available in KernelSU / APatch / MMRL / KsuWebUI."
ui_print ""
