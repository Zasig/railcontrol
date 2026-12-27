#!/bin/bash
# Resets a RailControl instance to an empty database for a fresh import.
# Keeps the settings (language, ...) and sets control 10 to an Intellibox II on SERIAL
# (or keeps the virtual control when SERIAL is empty). The old database is saved as
# DIR/backup-<date>-<time>.sqlite.
#
# usage: reset-instance.sh DIR PORT [SERIAL]
#   DIR     working directory of the instance
#   PORT    web server port of the instance
#   SERIAL  serial device of the Intellibox, e.g. /dev/ttyS4 for COM5
set -e
DIR=$1; PORT=$2; SERIAL=$3
[ -n "$DIR" ] && [ -n "$PORT" ] || { sed -n 2,11p "$0"; exit 1; }
TOOLS=$(cd "$(dirname "$0")/.." && pwd)
URL=http://localhost:$PORT/
DB="$DIR/railcontrol.sqlite"

stop_instance() {
	curl -s -m 2 -o /dev/null "$URL" || return 0
	curl -s -m 5 -o /dev/null "$URL?cmd=shutdown" || true
	for i in $(seq 1 30); do curl -s -m 1 -o /dev/null "$URL" || break; sleep 1; done
	# the database is written after the web server is closed
	sleep 4
}

mkdir -p "$DIR"
stop_instance
SETTINGS="$DIR/settings-backup.sql"
rm -f "$SETTINGS"
if [ -f "$DB" ]; then
	# not railcontrol.sqlite.*: wdp_import_test.sh deletes these
	BACKUP="$DIR/backup-$(date +%Y%m%d-%H%M%S).sqlite"
	cp -p "$DB" "$BACKUP"
	echo "backup: $BACKUP ($(sqlite3 "$BACKUP" "SELECT count(*) FROM objects;") objects)"
	sqlite3 "$DB" ".mode insert settings" "SELECT * FROM settings;" > "$SETTINGS"
fi
"$TOOLS/wdp_import_test.sh" "$DIR" "$PORT" - | tail -1
stop_instance
if [ -s "$SETTINGS" ]; then
	sqlite3 "$DB" "DELETE FROM settings;" ".read $SETTINGS"
fi
if [ -n "$SERIAL" ]; then
	sqlite3 "$DB" "UPDATE hardware SET hardwaretype=21, name='IB', arg1='$SERIAL' WHERE controlid=10;"
fi
echo "control: $(sqlite3 "$DB" "SELECT controlid, name, arg1 FROM hardware;")"
echo "integrity: $(sqlite3 "$DB" "PRAGMA integrity_check;")"
