# LHSync module installation. lhsight reads the tracking cameras of a Quest Pro, Quest 3, Quest 3S or Quest 2.
DEV=$(getprop ro.product.device)
case "$DEV" in
  seacliff*) ui_print "- Quest Pro ($DEV)" ;;
  eureka*) ui_print "- Quest 3 ($DEV)" ;;
  panther*) ui_print "- Quest 3S ($DEV)" ;;
  hollywood*) ui_print "- Quest 2 ($DEV)" ;;
  *) ui_print "! $DEV is not a Quest Pro, Quest 3, Quest 3S or Quest 2: the driver's log shows which cameras lhsight finds" ;;
esac
# The QuestLHSync module (id questlhsync) is removed at the next reboot.
OLD=/data/adb/modules/questlhsync
if [ -d "$OLD" ]; then
  touch "$OLD/remove"
  ui_print "- QuestLHSync module: marked for removal at the next reboot"
fi
set_perm "$MODPATH/lhsyncd" 0 0 0755
set_perm "$MODPATH/frida-inject" 0 0 0755
ui_print "- lhsyncd starts at boot. Start it now with:"
ui_print "  su -c 'setsid sh $MODPATH/service.sh </dev/null >/dev/null 2>&1 &'"
