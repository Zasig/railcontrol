#!/bin/bash
# Fresh RailControl instance with a virtual control, imports a Win-Digipet project ZIP
# and optionally runs the feedback simulator in automode.
#
# usage: wdp_import_test.sh DIR PORT PROJECT.zip [rc_sim.py options...]
#   DIR      working directory of the test instance (database and log are deleted!)
#   PORT     web server port of the test instance
#   PROJECT.zip  "-" prepares the instance without importing
#   RC       RailControl binary, default: railcontrol next to this script's directory
# Without simulator options only the import is done and the instance keeps running.
set -e
DIR=$1; PORT=$2; ZIP=$3; shift 3 || { sed -n 2,10p "$0"; exit 1; }
TOOLS=$(cd "$(dirname "$0")" && pwd)
RC=${RC:-$TOOLS/../railcontrol}
URL=http://localhost:$PORT/

# Cygwin has no ss: there the web server is probed with curl and the instance is found by its working directory
listening() {
	if command -v ss >/dev/null; then ss -ltn | grep -q ":$PORT "; else curl -s -m 2 -o /dev/null "$URL"; fi
}
instance_pid() {
	if command -v ss >/dev/null; then
		ss -ltnp | grep ":$PORT " | sed -n 's/.*pid=\([0-9]*\).*/\1/p' | head -1
		return
	fi
	local dir p
	dir=$(cd "$DIR" && pwd -P)
	for p in /proc/[0-9]*; do
		case $(readlink "$p/exe" 2>/dev/null) in */railcontrol|*/railcontrol.exe) ;; *) continue ;; esac
		[ "$(readlink "$p/cwd" 2>/dev/null)" = "$dir" ] && { echo "${p#/proc/}"; return 0; }
	done
	# no instance in DIR, also when an instance in another directory was checked last (set -e)
	return 0
}

# waits until the process has ended, the port is closed before the database is written
stop() {
	local pid
	pid=$(instance_pid)
	[ -n "$pid" ] || return 0
	curl -s -m 5 -o /dev/null "$URL?cmd=shutdown" || true
	for i in $(seq 1 15); do kill -0 "$pid" 2>/dev/null || return 0; sleep 1; done
	# shutdown waits for locos in automode
	kill "$pid" 2>/dev/null || true
	for i in $(seq 1 30); do kill -0 "$pid" 2>/dev/null || return 0; sleep 1; done
	kill -9 "$pid" 2>/dev/null || true
	for i in $(seq 1 5); do kill -0 "$pid" 2>/dev/null || return 0; sleep 1; done
	echo "instance on port $PORT does not stop" >&2; exit 1
}
start() {
	(cd "$DIR" && "$RC" -d --config=railcontrol.conf)
	for i in $(seq 1 15); do listening && return 0; sleep 1; done
	echo "instance on port $PORT does not start" >&2; exit 1
}

mkdir -p "$DIR"
[ -e "$DIR/html" ] || ln -s "$TOOLS/../html" "$DIR/html"
printf "dbfilename = railcontrol.sqlite\nwebserverport = %s\n" "$PORT" > "$DIR/railcontrol.conf"
stop
rm -f "$DIR"/railcontrol.sqlite* "$DIR"/railcontrol.log*
# first start creates the database, then add the virtual control, English log texts
# and route selection "longest unused" so that automode uses all routes
start
stop
sqlite3 "$DIR/railcontrol.sqlite" "INSERT INTO hardware VALUES (10, 1, 'Virtuell', '', '', '', '', '');
	DELETE FROM settings WHERE key IN ('Language', 'SelectRouteApproach');
	INSERT INTO settings VALUES ('Language', '0');
	INSERT INTO settings VALUES ('SelectRouteApproach', '4');"
start
# PROJECT.zip "-" only prepares the instance, the import is then done with the button of the web interface
[ "$ZIP" != "-" ] || { echo "instance ready: $URL"; exit 0; }
curl -s -m 300 -o "$DIR/import_result.html" -F cmd=wdpimportrun -F control=10 \
	-F locos=on -F accessories=on -F feedbacks=on -F tracks=on -F routes=on \
	-F "file=@$ZIP;type=application/zip" "$URL"
sed -e 's/<[^>]*>/\n/g' "$DIR/import_result.html" | grep -v '^\s*$' | grep -i 'import' | head -3
curl -s -m 10 "$URL?cmd=wdpimportreport" \
	| sed -e 's/<br[^>]*>/\n/g;s/<\/\(li\|h[0-9]\|p\|tr\)>/\n/g;s/<[^>]*>//g' | grep -v '^\s*$' > "$DIR/import_report.txt"
echo "import report: $DIR/import_report.txt"
if [ $# -gt 0 ]; then
	python3 "$TOOLS/rc_sim.py" "$DIR" --url "$URL" "$@"
fi
