# Inside the guest. Check that a dead child is replaced before the
# load, and that TERM on the supervisor reaps both children.
mkdir -p /tmp/www
echo static-ok > /tmp/www/s.txt
case $(uname -m) in
trivm) clients=300 ;;
*) clients=2000 ;;
esac
printf 'port 8097\nroot /tmp/www\nworkers %s\nmax_connections %s\nkeepalive_timeout 480\n' "${1:-2}" "$clients" > /tmp/load.conf
httpd -f /tmp/load.conf &
parent=$!
children() {
    grep -l "^PPid:[[:space:]]*$parent$" /proc/[0-9]*/status 2>/dev/null |
        cut -d / -f 3
}
pair() {
    for i in $(seq 1 100); do
        set -- $(children)
        if [ "$#" = 2 ] && [ "$1" != "$old" ] && [ "$2" != "$old" ]; then
            first=$1
            second=$2
            return 0
        fi
    done
    return 1
}
old=
pair || exit 1
old=$first
kill -9 "$old" || exit 1
pair || exit 1
echo WORKERS-READY
load 127.0.0.1 8097 "$clients" 2 || exit 1
kill "$parent" && wait "$parent" || exit 1
[ ! -d /proc/$first ] && [ ! -d /proc/$second ] && echo SCALE-OK
