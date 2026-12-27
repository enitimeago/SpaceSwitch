#!/system/bin/sh
# LHSync: keeps lhsyncd running. lhsyncd starts and stops lhsight itself while PCs are connected.
MODDIR=${0%/*}
RUN=/dev/.lhsync
OLD_RUN=/dev/.questlhsync
until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done
mkdir -p $RUN/tmp
chmod 0755 $RUN $RUN/tmp
# A start without a reboot (update, first install, the QuestLHSync module still running): the running loops stop, then
# every lhsyncd, which stops its lhsight.
[ -f $RUN/service.pid ] && kill "$(cat $RUN/service.pid)" 2>/dev/null
[ -f $OLD_RUN/service.pid ] && kill "$(cat $OLD_RUN/service.pid)" 2>/dev/null
if pkill -x lhsyncd; then
  i=0
  while pidof lhsyncd >/dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
fi
(
  while [ ! -e "$MODDIR/disable" ] && [ ! -e "$MODDIR/remove" ]; do
    "$MODDIR/lhsyncd" "$MODDIR"
    [ $? = 3 ] && sleep 30   # exit status 3: the ports are in use
    sleep 5
  done
) </dev/null >/dev/null 2>&1 &
echo $! > $RUN/service.pid
